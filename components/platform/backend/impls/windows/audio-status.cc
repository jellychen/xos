/**
 * @file audio-status.cc
 * @brief Reads and controls the default Windows audio endpoint.
 */

#include "observation.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "com-pointer.h"
#include "status-error.h"

#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <objbase.h>

#include <cmath>

namespace XOS::Platform::Internal {

class AudioEndpoint {
public:

    /**
     * @brief Opens the default multimedia render endpoint inside a COM apartment.
     */
    AudioEndpoint() {
        if (FAILED(init_) && init_ != RPC_E_CHANGED_MODE) {
            status_ = init_;
            return;
        }
        ComPointer<IMMDeviceEnumerator> enumerator;
        status_ = CoCreateInstance(
            __uuidof(MMDeviceEnumerator),
            nullptr,
            CLSCTX_INPROC_SERVER,
            __uuidof(IMMDeviceEnumerator),
            reinterpret_cast<void**>(&enumerator.value_));
        if (SUCCEEDED(status_)) {
            status_ =
                enumerator.value_->GetDefaultAudioEndpoint(eRender, eMultimedia, &device_.value_);
        }
        if (SUCCEEDED(status_)) {
            status_ = device_.value_->Activate(
                __uuidof(IAudioEndpointVolume),
                CLSCTX_INPROC_SERVER,
                nullptr,
                reinterpret_cast<void**>(&volume_.value_));
        }
    }

    /**
     * @brief Releases endpoint interfaces before leaving the COM apartment.
     */
    ~AudioEndpoint() {
        if (volume_.value_) {
            volume_.value_->Release();
            volume_.value_ = nullptr;
        }
        if (device_.value_) {
            device_.value_->Release();
            device_.value_ = nullptr;
        }
        if (SUCCEEDED(init_)) {
            CoUninitialize();
        }
    }

    HRESULT                          init_   = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    HRESULT                          status_ = E_FAIL;
    ComPointer<IMMDevice>            device_;
    ComPointer<IAudioEndpointVolume> volume_;
};

/**
 * @brief Reads the default endpoint volume, mute and device identifier.
 * @return The default output snapshot or the underlying native error.
 */
Result<AudioStatus> WindowsAudio() {
    AudioEndpoint endpoint;
    if (!endpoint.volume_.value_) {
        return WindowsStatusError(static_cast<DWORD>(endpoint.status_));
    }
    AudioStatus audio;
    float       volume = 0;
    BOOL        mute   = FALSE;
    LPWSTR      id     = nullptr;
    if (SUCCEEDED(endpoint.volume_.value_->GetMasterVolumeLevelScalar(&volume)) && volume >= 0 &&
        volume <= 1) {
        audio.volume_percent_ = ValidPercent(std::lround(volume * 100));
    }
    if (SUCCEEDED(endpoint.volume_.value_->GetMute(&mute))) {
        audio.muted_ = mute != FALSE;
    }
    if (SUCCEEDED(endpoint.device_.value_->GetId(&id)) && id) {
        audio.output_ = WindowsStatusUtf8(id);
    }
    CoTaskMemFree(id);
    return audio;
}

/**
 * @brief Writes the requested percentage to the default WASAPI endpoint.
 * @param percent Requested level in the inclusive range 0 through 100.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult WindowsSetVolume(int percent) {
    AudioEndpoint endpoint;
    if (endpoint.volume_.value_) {
        endpoint.status_ =
            endpoint.volume_.value_->SetMasterVolumeLevelScalar(percent / 100.0f, nullptr);
    }
    return SUCCEEDED(endpoint.status_)
               ? ActionResult(std::monostate{})
               : ActionResult(WindowsStatusError(static_cast<DWORD>(endpoint.status_)));
}

/**
 * @brief Updates mute on the default WASAPI endpoint.
 * @param muted Whether the output should be muted.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult WindowsSetMute(bool muted) {
    AudioEndpoint endpoint;
    if (endpoint.volume_.value_) {
        endpoint.status_ = endpoint.volume_.value_->SetMute(muted, nullptr);
    }
    return SUCCEEDED(endpoint.status_)
               ? ActionResult(std::monostate{})
               : ActionResult(WindowsStatusError(static_cast<DWORD>(endpoint.status_)));
}

}  // namespace XOS::Platform::Internal
