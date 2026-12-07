/**
 * @file audio-devices.cc
 * @brief Reads headphone and microphone endpoints from the Windows audio service.
 */

#include "observation.h"
#include "status-error.h"
#include "com-pointer.h"
#include "../../../../../common/functional/scope-exit.h"

#include <mmdeviceapi.h>
#include <objbase.h>

namespace XOS::Platform::Internal {
namespace {

// The MMDevice audio endpoint form-factor property key defined by the Windows SDK.
constexpr PROPERTYKEY kFormFactor{
    {0x1da5d803, 0xd492, 0x4edd, {0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e}},
    0
};

/**
 * @brief Copies an endpoint identifier and releases the native COM allocation.
 * @param device Audio endpoint to identify.
 * @return Identifier or an empty value when the endpoint is no longer accessible.
 */
std::string EndpointId(IMMDevice& device) {
    LPWSTR                  id = nullptr;
    const XOS::Common::ScopeExit release([&]() noexcept { CoTaskMemFree(id); });
    return SUCCEEDED(device.GetId(&id)) && id ? WindowsStatusUtf8(id) : std::string{};
}

/**
 * @brief Collects one direction of headphone or microphone endpoints.
 * @param snapshot Destination audio inventory.
 * @param enumerator Connected MMDevice enumerator.
 * @param flow Rendering or capture direction.
 * @return The native enumeration status.
 */
HRESULT
AppendEndpoints(AudioDevicesStatus& snapshot, IMMDeviceEnumerator& enumerator, EDataFlow flow) {
    ComPointer<IMMDeviceCollection> devices;
    auto                            status = enumerator.EnumAudioEndpoints(
        flow,
        DEVICE_STATE_ACTIVE | DEVICE_STATE_UNPLUGGED | DEVICE_STATE_DISABLED,
        &devices.value_);
    if (FAILED(status)) {
        return status;
    }
    UINT count = 0;
    status     = devices.value_->GetCount(&count);
    if (FAILED(status)) {
        return status;
    }
    ComPointer<IMMDevice> selected;
    std::string           selectedId;
    if (SUCCEEDED(enumerator.GetDefaultAudioEndpoint(flow, eMultimedia, &selected.value_))) {
        selectedId = EndpointId(*selected.value_);
    }
    for (UINT index = 0; index < count; ++index) {
        ComPointer<IMMDevice>      device;
        ComPointer<IPropertyStore> properties;
        DWORD                      state = 0;
        if (FAILED(devices.value_->Item(index, &device.value_)) ||
            FAILED(device.value_->GetState(&state)) ||
            FAILED(device.value_->OpenPropertyStore(STGM_READ, &properties.value_))) {
            continue;
        }
        PROPVARIANT             factor{};
        const XOS::Common::ScopeExit clear([&]() noexcept { PropVariantClear(&factor); });
        if (FAILED(properties.value_->GetValue(kFormFactor, &factor)) || factor.vt != VT_UI4) {
            continue;
        }
        const bool capture = flow == eCapture;
        const bool speaker = !capture && factor.ulVal == Speakers;
        if (!speaker && factor.ulVal != Headset &&
            factor.ulVal != (capture ? Microphone : Headphones)) {
            continue;
        }
        auto id = EndpointId(*device.value_);
        if (id.empty()) {
            continue;
        }
        const bool active = !selectedId.empty() && id == selectedId;
        snapshot.devices_.push_back(
            {.id_        = std::move(id),
             .kind_      = capture   ? AudioDeviceKind::MICROPHONE
                           : speaker ? AudioDeviceKind::SPEAKER
                                     : AudioDeviceKind::HEADPHONES,
             .connected_ = state == DEVICE_STATE_DISABLED
                               ? std::nullopt
                               : std::optional<bool>(state == DEVICE_STATE_ACTIVE),
             .active_    = active,
             .built_in_  = speaker || (capture && factor.ulVal == Microphone)
                               ? std::nullopt
                               : std::optional<bool>(false)});
    }
    return S_OK;
}

}  // namespace

/**
 * @brief Reads classified Windows audio endpoints without opening an audio stream.
 * @return Endpoint connection and default-route state or a Windows audio error.
 */
Result<AudioDevicesStatus> ReadNativeAudioDevices() {
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE) {
        return WindowsStatusError(static_cast<DWORD>(apartment));
    }
    const XOS::Common::ScopeExit         uninitialize([&]() noexcept {
        if (SUCCEEDED(apartment)) {
            CoUninitialize();
        }
    });
    ComPointer<IMMDeviceEnumerator> enumerator;
    auto                            status = CoCreateInstance(
        __uuidof(MMDeviceEnumerator),
        nullptr,
        CLSCTX_INPROC_SERVER,
        __uuidof(IMMDeviceEnumerator),
        reinterpret_cast<void**>(&enumerator.value_));
    AudioDevicesStatus snapshot;
    if (SUCCEEDED(status)) {
        status = AppendEndpoints(snapshot, *enumerator.value_, eRender);
    }
    if (SUCCEEDED(status)) {
        status = AppendEndpoints(snapshot, *enumerator.value_, eCapture);
    }
    if (FAILED(status)) {
        return WindowsStatusError(static_cast<DWORD>(status));
    }
    return snapshot;
}

}  // namespace XOS::Platform::Internal
