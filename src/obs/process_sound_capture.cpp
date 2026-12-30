// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/process_sound_capture.hpp"

#include "obs/sound_mixer.hpp"

#include <obs.h>

#include <windows.h>

#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <new>
#include <thread>
#include <utility>

namespace sentiment::obs {

namespace {

using Microsoft::WRL::ComPtr;

// the format asked of Windows, which converts to it: what libobs mixes in
constexpr DWORD kSampleRate = 48000;
constexpr WORD kChannels = 2;

// how long Windows may take to open the capture, and how long to wait before trying again
constexpr DWORD kActivateTimeoutMs = 3000;
constexpr DWORD kRetryMs = 1000;

// how often in a row Windows may refuse a process before it is given up
constexpr int kMostRefusals = 3;

// keeps COM running from the first call until the process ends, for every thread. a thread that set it
// up for itself would, on leaving, shut it down under the Windows thread that reports an activation
void keep_com_running()
{
    static const HRESULT kept = [] {
        CO_MTA_USAGE_COOKIE cookie{};
        return ::CoIncrementMTAUsage(&cookie);
    }();
    static_cast<void>(kept);
}

// a Windows event that is closed with it
class Event {
public:
    Event()
        : handle_{::CreateEventW(nullptr, FALSE, FALSE, nullptr)}
    {
        if (handle_ == nullptr) {
            throw std::bad_alloc{};
        }
    }

    ~Event() { ::CloseHandle(handle_); }

    Event(const Event&) = delete;
    Event& operator=(const Event&) = delete;

    HANDLE get() const { return handle_; }

private:
    HANDLE handle_;
};

// told by Windows, on a thread of its own, that opening the capture ended. it is counted, so one
// that is told after the wait gave up is still there
class ActivationHandler
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          Microsoft::WRL::FtmBase, IActivateAudioInterfaceCompletionHandler> {
public:
    // the result is read from the operation by the thread that waits
    STDMETHOD(ActivateCompleted)(IActivateAudioInterfaceAsyncOperation*) override
    {
        ::SetEvent(done_.get());
        return S_OK;
    }

    // whether it ended in time
    bool wait() const { return ::WaitForSingleObject(done_.get(), kActivateTimeoutMs) == WAIT_OBJECT_0; }

private:
    Event done_;
};

// opens a capture of the process's sound, or of all but it, ready to start; empty with the reason in
// result if Windows can't
ComPtr<IAudioClient> open_capture(std::uint32_t process_id, ProcessSound sound, HRESULT& result)
{
    AUDIOCLIENT_ACTIVATION_PARAMS parameters{};
    parameters.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    parameters.ProcessLoopbackParams.TargetProcessId = process_id;
    parameters.ProcessLoopbackParams.ProcessLoopbackMode = sound == ProcessSound::only
                                                               ? PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE
                                                               : PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;
    PROPVARIANT argument{};
    argument.vt = VT_BLOB;
    argument.blob.cbSize = sizeof(parameters);
    argument.blob.pBlobData = reinterpret_cast<BYTE*>(&parameters);

    const ComPtr<ActivationHandler> handler = Microsoft::WRL::Make<ActivationHandler>();
    ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
    result = ::ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &argument,
                                           handler.Get(), &operation);
    if (FAILED(result)) {
        return nullptr;
    }
    if (!handler->wait()) {
        result = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        return nullptr;
    }
    HRESULT activated = E_FAIL;
    ComPtr<IUnknown> opened;
    ComPtr<IAudioClient> client;
    result = operation->GetActivateResult(&activated, &opened);
    if (SUCCEEDED(result)) {
        result = activated;
    }
    if (SUCCEEDED(result)) {
        result = opened.As(&client);
    }
    if (FAILED(result)) {
        return nullptr;
    }

    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    format.nChannels = kChannels;
    format.nSamplesPerSec = kSampleRate;
    format.wBitsPerSample = 32;
    format.nBlockAlign = kChannels * sizeof(float);
    format.nAvgBytesPerSec = kSampleRate * format.nBlockAlign;
    result = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                0, 0, &format, nullptr);
    return SUCCEEDED(result) ? client : nullptr;
}

} // namespace

// the thread and what it works with
class ProcessSoundCapture::Worker {
public:
    // starts capturing
    Worker(obs_source_t* source, std::string what, SoundChoice choice)
        : source_{source}
        , what_{std::move(what)}
        , choice_{std::move(choice)}
        , mixer_{kChannels, kSampleRate, [this](const SoundMixer::Packet& sum) { pass_on(sum); }}
        , thread_{[this] { run(); }}
    {
    }

    // stops and waits for the thread
    ~Worker()
    {
        ::SetEvent(stop_.get());
        thread_.join();
    }

    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

private:
    // an open capture of one process
    struct Capture {
        std::uint32_t process_id = 0;
        std::size_t input = 0;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> packets;
    };

    // captures until told to stop, looking now and then for what there is to capture
    void run()
    {
        keep_com_running();
        const HANDLE events[] = {stop_.get(), ready_.get()};
        const auto look_delay = static_cast<ULONGLONG>(choice_.look_delay.count());
        const auto wait = static_cast<DWORD>(std::min<ULONGLONG>(look_delay, kRetryMs));
        ULONGLONG look_at = 0;
        for (;;) {
            const ULONGLONG now = ::GetTickCount64();
            if (now >= look_at) {
                look_at = now + (update_captures() ? look_delay : wait);
            }
            // the timeout notices a capture that ended without an event
            if (::WaitForMultipleObjects(2, events, FALSE, wait) == WAIT_OBJECT_0) {
                break;
            }
            if (!read_captures()) {
                look_at = std::min<ULONGLONG>(look_at, ::GetTickCount64() + wait);
            }
        }
        for (const Capture& capture : captures_) {
            capture.client->Stop();
        }
        captures_.clear();
    }

    // opens and closes captures until they are those of the processes there are now; false if one
    // couldn't be opened. those that stay go on without a gap
    bool update_captures()
    {
        WantedSound wanted = choice_.find();
        if (wanted.processes.size() > SoundMixer::kMaxInputs) {
            wanted.processes.resize(SoundMixer::kMaxInputs);
        }
        const bool same_sound = wanted.sound == wanted_.sound;
        wanted_ = std::move(wanted);
        const std::vector<std::uint32_t>& processes = wanted_.processes;
        std::erase_if(refusals_, [&processes](const auto& refusal) {
            return std::find(processes.begin(), processes.end(), refusal.first) == processes.end();
        });
        std::erase_if(captures_, [&](const Capture& capture) {
            if (same_sound && std::find(processes.begin(), processes.end(), capture.process_id) != processes.end()) {
                return false;
            }
            capture.client->Stop();
            mixer_.remove_input(capture.input);
            return true;
        });
        HRESULT failure = S_OK;
        for (const std::uint32_t process_id : processes) {
            const bool open = std::any_of(captures_.begin(), captures_.end(), [process_id](const Capture& capture) {
                return capture.process_id == process_id;
            });
            const HRESULT result = open ? S_OK : start_capture(process_id);
            if (FAILED(result)) {
                failure = result;
                count_refusal(process_id);
            } else {
                refusals_.erase(process_id);
            }
        }
        // once, as it may go on for as long as the PC has no sound. not while others are captured: a
        // helper that just ended can't be
        if (FAILED(failure) && captures_.empty() && !warned_) {
            blog(LOG_WARNING, "%s can't be captured (0x%08lX): trying again every second", what_.c_str(),
                 static_cast<unsigned long>(failure));
            warned_ = true;
        }
        return SUCCEEDED(failure);
    }

    // tells of a process that can't be captured, unless nothing can, which passes
    void count_refusal(std::uint32_t process_id)
    {
        if (choice_.refused && ++refusals_[process_id] == kMostRefusals) {
            if (process_sound_available()) {
                choice_.refused(process_id);
            } else {
                refusals_.erase(process_id);
            }
        }
    }

    // opens a capture of the process and adds it to the others
    HRESULT start_capture(std::uint32_t process_id)
    {
        HRESULT result = S_OK;
        Capture capture{.process_id = process_id, .client = open_capture(process_id, wanted_.sound, result)};
        if (!capture.client) {
            return result;
        }
        result = capture.client->SetEventHandle(ready_.get());
        if (SUCCEEDED(result)) {
            result = capture.client->GetService(IID_PPV_ARGS(&capture.packets));
        }
        if (SUCCEEDED(result)) {
            result = capture.client->Start();
        }
        if (SUCCEEDED(result)) {
            capture.input = mixer_.add_input();
            captures_.push_back(std::move(capture));
        }
        return result;
    }

    // takes every packet that is waiting, and lets go of the captures that ended; false if one did
    bool read_captures()
    {
        const std::size_t ended = std::erase_if(captures_, [this](const Capture& capture) {
            if (SUCCEEDED(read(capture))) {
                return false;
            }
            mixer_.remove_input(capture.input);
            return true;
        });
        return ended == 0;
    }

    // gives the mixer every packet of the capture that is waiting
    HRESULT read(const Capture& capture)
    {
        for (;;) {
            UINT32 waiting = 0;
            HRESULT result = capture.packets->GetNextPacketSize(&waiting);
            if (FAILED(result) || waiting == 0) {
                return result;
            }
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            UINT64 time = 0;
            result = capture.packets->GetBuffer(&data, &frames, &flags, nullptr, &time);
            if (FAILED(result)) {
                return result;
            }
            const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
            mixer_.add(capture.input, {time, frames, silent ? nullptr : reinterpret_cast<const float*>(data)});
            capture.packets->ReleaseBuffer(frames);
        }
    }

    // gives libobs the sum. silence needs no packet: libobs fills gaps with it
    void pass_on(const SoundMixer::Packet& sum)
    {
        obs_source_audio audio{};
        audio.data[0] = reinterpret_cast<const std::uint8_t*>(sum.samples);
        audio.frames = static_cast<std::uint32_t>(sum.frames);
        audio.speakers = SPEAKERS_STEREO;
        audio.format = AUDIO_FORMAT_FLOAT;
        audio.samples_per_sec = kSampleRate;
        // Windows counts in 100 ns on the clock libobs uses
        audio.timestamp = sum.time * 100;
        obs_source_output_audio(source_, &audio);
    }

    obs_source_t* source_;
    const std::string what_;
    const SoundChoice choice_;
    // the rest is only used by the thread
    SoundMixer mixer_;
    // what was asked for last, the captures that are open, and how often each of the others was refused
    WantedSound wanted_;
    std::vector<Capture> captures_;
    std::map<std::uint32_t, int> refusals_;
    bool warned_ = false;
    Event stop_;
    Event ready_;
    // last, so it starts once the rest is there
    std::thread thread_;
};

// opens a capture and lets it go
bool process_sound_available()
{
    keep_com_running();
    HRESULT result = S_OK;
    return open_capture(::GetCurrentProcessId(), ProcessSound::all_but, result) != nullptr;
}

// the worker starts its thread
ProcessSoundCapture::ProcessSoundCapture(obs_source* source, std::string what, SoundChoice choice)
    : worker_{std::make_unique<Worker>(source, std::move(what), std::move(choice))}
{
}

// the worker ends its thread
ProcessSoundCapture::~ProcessSoundCapture() = default;

} // namespace sentiment::obs
