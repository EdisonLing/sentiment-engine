// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/audio_devices.hpp"

#include <windows.h>

#include <mmdeviceapi.h>

// after mmdeviceapi.h, which declares the property key type it defines keys with
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>

namespace sentiment::platform {

namespace {

using Microsoft::WRL::ComPtr;

// COM on this thread for as long as this lives
class ComScope {
public:
    // a thread that already uses COM in the other mode is left as it is, which works too
    ComScope()
        : initialized_{SUCCEEDED(::CoInitializeEx(nullptr, COINIT_MULTITHREADED))}
    {
    }

    // undoes only what the constructor did
    ~ComScope()
    {
        if (initialized_) {
            ::CoUninitialize();
        }
    }

    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

private:
    bool initialized_;
};

// the UTF-8 of Windows's text
std::string narrow(const wchar_t* text)
{
    const int length = ::WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (length <= 1) {
        return {};
    }
    std::string result(static_cast<std::size_t>(length), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), length, nullptr, nullptr);
    result.pop_back();
    return result;
}

// the device's id, or empty if Windows won't say
std::string id_of(IMMDevice& device)
{
    wchar_t* id = nullptr;
    if (FAILED(device.GetId(&id))) {
        return {};
    }
    std::string result = narrow(id);
    ::CoTaskMemFree(id);
    return result;
}

// the name Windows shows for the device, or empty if Windows won't say
std::string name_of(IMMDevice& device)
{
    ComPtr<IPropertyStore> properties;
    if (FAILED(device.OpenPropertyStore(STGM_READ, &properties))) {
        return {};
    }
    PROPVARIANT value;
    ::PropVariantInit(&value);
    std::string name;
    if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR) {
        name = narrow(value.pwszVal);
    }
    ::PropVariantClear(&value);
    return name;
}

} // namespace

// asked fresh each time, as devices come and go
std::vector<AudioDeviceInfo> list_audio_devices(AudioDirection direction)
{
    // declared first, so COM outlives every pointer into it
    const ComScope com;
    const EDataFlow flow = direction == AudioDirection::output ? eRender : eCapture;
    std::vector<AudioDeviceInfo> devices;
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> collection;
    UINT count = 0;
    if (FAILED(::CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) ||
        FAILED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &collection)) ||
        FAILED(collection->GetCount(&count))) {
        return devices;
    }
    // none when there is no device of this direction
    std::string default_id;
    if (ComPtr<IMMDevice> device; SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eConsole, &device))) {
        default_id = id_of(*device.Get());
    }
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        if (FAILED(collection->Item(i, &device))) {
            continue;
        }
        std::string id = id_of(*device.Get());
        if (!id.empty()) {
            const bool is_default = id == default_id;
            devices.push_back({std::move(id), name_of(*device.Get()), is_default});
        }
    }
    return devices;
}

} // namespace sentiment::platform
