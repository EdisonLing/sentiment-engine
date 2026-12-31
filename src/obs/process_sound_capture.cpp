// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/process_sound_capture.hpp"

#include "obs/sound_mixer.hpp"

#include <obs.h>

#include <windows.h>

#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <mutex>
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

// how much sound Windows is asked to keep until it is read, in the 100 ns it counts in: a second. it may
// keep less
constexpr REFERENCE_TIME kKeptSound = 10'000'000;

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

// a Windows event that is closed with it. it ends one wait, or every one from then on if it stays set
class Event {
public:
    explicit Event(bool stays_set = false)
        : handle_{::CreateEventW(nullptr, stays_set ? TRUE : FALSE, FALSE, nullptr)}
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
                                kKeptSound, 0, &format, nullptr);
    return SUCCEEDED(result) ? client : nullptr;
}

} // namespace

// makes Windows run this thread before ordinary ones, as it does with others that handle sound
class AudioPriority {
public:
    AudioPriority()
        : task_{::AvSetMmThreadCharacteristicsW(L"Audio", &index_)}
    {
    }

    ~AudioPriority()
    {
        if (task_ != nullptr) {
            ::AvRevertMmThreadCharacteristics(task_);
        }
    }

    AudioPriority(const AudioPriority&) = delete;
    AudioPriority& operator=(const AudioPriority&) = delete;

private:
    DWORD index_ = 0;
    HANDLE task_;
};

// the threads and what they work with. one looks for what there is to capture and opens it, the other
// one reads the sound. Windows keeps it for some hundredths of a second only, so reading can't wait for
// the rest, which takes longer on a busy PC
class ProcessSoundCapture::Worker {
public:
    // starts capturing
    Worker(obs_source_t* source, std::string what, SoundChoice choice)
        : source_{source}
        , what_{std::move(what)}
        , choice_{std::move(choice)}
        , mixer_{kChannels, kSampleRate, [this](const SoundMixer::Packet& sum) { pass_on(sum); }}
    {
        reader_ = std::thread{[this] { read_all(); }};
        try {
            looker_ = std::thread{[this] { look(); }};
        } catch (...) {
            ::SetEvent(stop_.get());
            reader_.join();
            throw;
        }
    }

    // stops and waits for the threads
    ~Worker()
    {
        ::SetEvent(stop_.get());
        looker_.join();
        reader_.join();
    }

    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

private:
    // an open capture of one process
    struct Capture {
        // tells it from an earlier one of the same process
        std::uint64_t number = 0;
        std::uint32_t process_id = 0;
        std::size_t input = 0;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> packets;
    };

    // a capture as the looking thread remembers it
    struct Opened {
        std::uint64_t number = 0;
        std::uint32_t process_id = 0;
    };

    // looks now and then for what there is to capture, until told to stop
    void look()
    {
        keep_com_running();
        const HANDLE events[] = {stop_.get(), ended_.get()};
        const auto look_delay = static_cast<DWORD>(choice_.look_delay.count());
        const DWORD retry = std::min<DWORD>(look_delay, kRetryMs);
        for (;;) {
            const DWORD delay = update_captures() ? look_delay : retry;
            const DWORD woken = ::WaitForMultipleObjects(2, events, FALSE, delay);
            // one that ended isn't opened again at once, as that can fail for a moment
            if (woken == WAIT_OBJECT_0 ||
                (woken == WAIT_OBJECT_0 + 1 && ::WaitForSingleObject(stop_.get(), retry) == WAIT_OBJECT_0)) {
                break;
            }
        }
    }

    // opens captures and has others closed until they are those of the processes there are now; false if
    // one couldn't be opened. those that stay go on without a gap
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
        forget_ended();
        std::vector<std::uint64_t> to_close;
        std::erase_if(opened_, [&](const Opened& opened) {
            if (same_sound && std::find(processes.begin(), processes.end(), opened.process_id) != processes.end()) {
                return false;
            }
            to_close.push_back(opened.number);
            return true;
        });
        std::vector<Capture> to_add;
        HRESULT failure = S_OK;
        for (const std::uint32_t process_id : processes) {
            const bool open = std::any_of(opened_.begin(), opened_.end(), [process_id](const Opened& opened) {
                return opened.process_id == process_id;
            });
            const HRESULT result = open ? S_OK : start_capture(process_id, to_add);
            if (FAILED(result)) {
                failure = result;
                count_refusal(process_id);
            } else {
                refusals_.erase(process_id);
            }
        }
        hand_over(std::move(to_close), std::move(to_add));
        // once, as it may go on for as long as the PC has no sound. not while others are captured: a
        // helper that just ended can't be
        if (FAILED(failure) && opened_.empty() && !warned_) {
            blog(LOG_WARNING, "%s can't be captured (0x%08lX): trying again every second", what_.c_str(),
                 static_cast<unsigned long>(failure));
            warned_ = true;
        }
        return SUCCEEDED(failure);
    }

    // so that they are opened anew
    void forget_ended()
    {
        const std::lock_guard lock{mutex_};
        for (const std::uint64_t number : ended_numbers_) {
            std::erase_if(opened_, [number](const Opened& opened) { return opened.number == number; });
        }
        ended_numbers_.clear();
    }

    // tells the reading thread, all at once, so no process is in the sum twice or missing in between
    void hand_over(std::vector<std::uint64_t> to_close, std::vector<Capture> to_add)
    {
        if (to_close.empty() && to_add.empty()) {
            return;
        }
        const std::lock_guard lock{mutex_};
        to_close_.insert(to_close_.end(), to_close.begin(), to_close.end());
        std::move(to_add.begin(), to_add.end(), std::back_inserter(to_add_));
        ::SetEvent(changed_.get());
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

    // opens a capture of the process and adds it to the list
    HRESULT start_capture(std::uint32_t process_id, std::vector<Capture>& captures)
    {
        HRESULT result = S_OK;
        Capture capture{.number = ++last_number_,
                        .process_id = process_id,
                        .client = open_capture(process_id, wanted_.sound, result)};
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
            opened_.push_back({capture.number, process_id});
            captures.push_back(std::move(capture));
        }
        return result;
    }

    // reads the captures until told to stop
    void read_all()
    {
        keep_com_running();
        const AudioPriority priority;
        const HANDLE events[] = {stop_.get(), changed_.get(), ready_.get()};
        // the timeout notices a capture that ended without an event
        const DWORD wait = std::min<DWORD>(static_cast<DWORD>(choice_.look_delay.count()), kRetryMs);
        while (::WaitForMultipleObjects(3, events, FALSE, wait) != WAIT_OBJECT_0) {
            // what those to be closed still have belongs to the sum
            read_captures();
            take_changes();
        }
        for (const Capture& capture : captures_) {
            capture.client->Stop();
        }
        captures_.clear();
    }

    // closes and adds what the looking thread asked for
    void take_changes()
    {
        std::vector<std::uint64_t> to_close;
        std::vector<Capture> to_add;
        {
            const std::lock_guard lock{mutex_};
            to_close.swap(to_close_);
            to_add.swap(to_add_);
        }
        const auto closes = [&to_close](const Capture& capture) {
            return std::find(to_close.begin(), to_close.end(), capture.number) != to_close.end();
        };
        // opened and closed since the last time
        std::erase_if(to_add, closes);
        std::erase_if(captures_, [&](const Capture& capture) {
            if (!closes(capture)) {
                return false;
            }
            capture.client->Stop();
            mixer_.remove_input(capture.input);
            return true;
        });
        for (Capture& capture : to_add) {
            capture.input = mixer_.add_input();
            captures_.push_back(std::move(capture));
        }
    }

    // takes every packet that is waiting, and lets go of the captures that ended. one packet of each in
    // turn, as after a delay there are many, and the mixer doesn't wait long for those that lag
    void read_captures()
    {
        for (bool more = true; more;) {
            more = false;
            std::erase_if(captures_, [&](const Capture& capture) {
                if (SUCCEEDED(read_packet(capture, more))) {
                    return false;
                }
                mixer_.remove_input(capture.input);
                const std::lock_guard lock{mutex_};
                ended_numbers_.push_back(capture.number);
                ::SetEvent(ended_.get());
                return true;
            });
        }
    }

    // gives the mixer the next packet of the capture; more is set if there was one
    HRESULT read_packet(const Capture& capture, bool& more)
    {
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
        more = true;
        return S_OK;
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
    // set for both threads until the end
    Event stop_{true};
    // a capture has packets, one was opened or is to be closed, and one ended
    Event ready_;
    Event changed_;
    Event ended_;

    // only used by the looking thread: what was asked for last, what is open, and how often each of the
    // others was refused
    WantedSound wanted_;
    std::vector<Opened> opened_;
    std::uint64_t last_number_ = 0;
    std::map<std::uint32_t, int> refusals_;
    bool warned_ = false;

    // only used by the reading thread
    SoundMixer mixer_;
    std::vector<Capture> captures_;

    // what one thread tells the other
    std::mutex mutex_;
    std::vector<std::uint64_t> to_close_;
    std::vector<Capture> to_add_;
    std::vector<std::uint64_t> ended_numbers_;

    std::thread reader_;
    std::thread looker_;
};

// opens a capture and lets it go
bool process_sound_available()
{
    keep_com_running();
    HRESULT result = S_OK;
    return open_capture(::GetCurrentProcessId(), ProcessSound::all_but, result) != nullptr;
}

// the worker starts its threads
ProcessSoundCapture::ProcessSoundCapture(obs_source* source, std::string what, SoundChoice choice)
    : worker_{std::make_unique<Worker>(source, std::move(what), std::move(choice))}
{
}

// the worker ends its threads
ProcessSoundCapture::~ProcessSoundCapture() = default;

} // namespace sentiment::obs
