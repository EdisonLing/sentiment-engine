// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/desktop_sound_source.hpp"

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

namespace sentiment::obs {

namespace {

using Microsoft::WRL::ComPtr;

// the format asked of Windows, which converts to it: what libobs mixes in
constexpr DWORD kSampleRate = 48000;
constexpr WORD kChannels = 2;

// how long Windows may take to open the capture, and how long to wait before trying again
constexpr DWORD kActivateTimeoutMs = 3000;
constexpr DWORD kRetryMs = 1000;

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

// opens a capture of all sound but this process's, ready to start; empty with the reason in result
// if Windows can't
ComPtr<IAudioClient> open_capture(HRESULT& result)
{
    AUDIOCLIENT_ACTIVATION_PARAMS parameters{};
    parameters.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    parameters.ProcessLoopbackParams.TargetProcessId = ::GetCurrentProcessId();
    parameters.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;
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

// captures on a thread of its own and hands the sound to its libobs source
class DesktopSoundCapture {
public:
    // starts capturing; the source must outlive this
    explicit DesktopSoundCapture(obs_source_t* source)
        : source_{source}
        , thread_{[this] { run(); }}
    {
    }

    // stops and waits for the thread
    ~DesktopSoundCapture()
    {
        ::SetEvent(stop_.get());
        thread_.join();
    }

    DesktopSoundCapture(const DesktopSoundCapture&) = delete;
    DesktopSoundCapture& operator=(const DesktopSoundCapture&) = delete;

private:
    // captures until told to stop, opening the capture again when it ends by itself, as when
    // Windows's audio service restarts
    void run()
    {
        keep_com_running();
        bool warned = false;
        do {
            const HRESULT result = capture();
            if (SUCCEEDED(result)) {
                return;
            }
            // once, as it may go on for as long as the PC has no sound
            if (!warned) {
                blog(LOG_WARNING, "the desktop sound can't be captured (0x%08lX): trying again every second",
                     static_cast<unsigned long>(result));
                warned = true;
            }
        } while (::WaitForSingleObject(stop_.get(), kRetryMs) == WAIT_TIMEOUT);
    }

    // captures until told to stop, which is a success, or until Windows reports an error
    HRESULT capture()
    {
        HRESULT result = S_OK;
        const ComPtr<IAudioClient> client = open_capture(result);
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
        // the timeout notices a capture that ended without an event
        while (::WaitForMultipleObjects(2, events, FALSE, kRetryMs) != WAIT_OBJECT_0) {
            result = pass_on(*packets.Get());
            if (FAILED(result)) {
                return result;
            }
        }
        client->Stop();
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
    Event stop_;
    Event ready_;
    // last, so it starts once the rest is there
    std::thread thread_;
};

} // namespace

// libobs copies the description; its callbacks are C, so nothing may be thrown through them
void register_desktop_sound_source()
{
    obs_source_info info{};
    info.id = kDesktopSoundSourceId;
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
    info.get_name = [](void*) { return "Desktop sound without the engine's own"; };
    info.create = [](obs_data_t*, obs_source_t* source) -> void* {
        try {
            return new DesktopSoundCapture{source};
        } catch (...) {
            return nullptr;
        }
    };
    info.destroy = [](void* data) { delete static_cast<DesktopSoundCapture*>(data); };
    obs_register_source(&info);
}

// opens a capture and lets it go
bool desktop_sound_source_available()
{
    keep_com_running();
    HRESULT result = S_OK;
    return open_capture(result) != nullptr;
}

} // namespace sentiment::obs
