// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/process_sound_capture.hpp"

#include <obs.h>

#include <windows.h>

#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <cstdint>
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

// how often to look whether there is another process to capture
constexpr ULONGLONG kLookMs = 2000;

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
    Worker(obs_source_t* source, std::string what, ProcessSound sound, FindProcess find)
        : source_{source}
        , what_{std::move(what)}
        , sound_{sound}
        , find_{std::move(find)}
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
    // captures until told to stop, opening the capture again when it ends by itself
    void run()
    {
        keep_com_running();
        bool warned = false;
        DWORD wait = 0;
        while (::WaitForSingleObject(stop_.get(), wait) == WAIT_TIMEOUT) {
            process_ = find_(process_);
            if (!process_) {
                wait = kLookMs;
                continue;
            }
            const HRESULT result = capture();
            wait = FAILED(result) ? kRetryMs : 0;
            // once, as it may go on for as long as the PC has no sound
            if (FAILED(result) && !warned) {
                blog(LOG_WARNING, "%s can't be captured (0x%08lX): trying again every second", what_.c_str(),
                     static_cast<unsigned long>(result));
                warned = true;
            }
        }
    }

    // captures the process until told to stop or there is another one to capture, which are successes,
    // or until Windows reports an error
    HRESULT capture()
    {
        HRESULT result = S_OK;
        const ComPtr<IAudioClient> client = open_capture(*process_, sound_, result);
        if (!client) {
            return result;
        }
        ComPtr<IAudioCaptureClient> packets;
        result = client->SetEventHandle(ready_.get());
        if (SUCCEEDED(result)) {
            result = client->GetService(IID_PPV_ARGS(&packets));
        }
        if (SUCCEEDED(result)) {
            result = client->Start();
        }
        if (FAILED(result)) {
            return result;
        }
        const HANDLE events[] = {stop_.get(), ready_.get()};
        ULONGLONG looked = ::GetTickCount64();
        // the timeout notices a capture that ended without an event
        while (::WaitForMultipleObjects(2, events, FALSE, kRetryMs) != WAIT_OBJECT_0) {
            result = pass_on(*packets.Get());
            if (FAILED(result)) {
                return result;
            }
            if (::GetTickCount64() - looked >= kLookMs) {
                looked = ::GetTickCount64();
                if (find_(process_) != process_) {
                    client->Stop();
                    return S_OK;
                }
            }
        }
        client->Stop();
        // seen again by run, which ends for it
        ::SetEvent(stop_.get());
        return S_OK;
    }

    // gives libobs every packet that is waiting
    HRESULT pass_on(IAudioCaptureClient& packets)
    {
        for (;;) {
            UINT32 waiting = 0;
            HRESULT result = packets.GetNextPacketSize(&waiting);
            if (FAILED(result) || waiting == 0) {
                return result;
            }
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            UINT64 time = 0;
            result = packets.GetBuffer(&data, &frames, &flags, nullptr, &time);
            if (FAILED(result)) {
                return result;
            }
            // silence needs no packet: libobs fills gaps with it
            if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) == 0) {
                obs_source_audio audio{};
                audio.data[0] = data;
                audio.frames = frames;
                audio.speakers = SPEAKERS_STEREO;
                audio.format = AUDIO_FORMAT_FLOAT;
                audio.samples_per_sec = kSampleRate;
                // Windows counts in 100 ns on the clock libobs uses
                audio.timestamp = time * 100;
                obs_source_output_audio(source_, &audio);
            }
            packets.ReleaseBuffer(frames);
        }
    }

    obs_source_t* source_;
    const std::string what_;
    const ProcessSound sound_;
    const FindProcess find_;
    // the one captured, only used by the thread
    std::optional<std::uint32_t> process_;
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
ProcessSoundCapture::ProcessSoundCapture(obs_source* source, std::string what, ProcessSound sound, FindProcess find)
    : worker_{std::make_unique<Worker>(source, std::move(what), sound, std::move(find))}
{
}

// the worker ends its thread
ProcessSoundCapture::~ProcessSoundCapture() = default;

} // namespace sentiment::obs
