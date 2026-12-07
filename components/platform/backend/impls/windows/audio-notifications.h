/**
 * @file audio-notifications.h
 * @brief Receives Windows endpoint and default-device notifications.
 */

#ifndef NXR_PLATFORM_BACKEND_WINDOWS_AUDIO_NOTIFICATIONS_H
#define NXR_PLATFORM_BACKEND_WINDOWS_AUDIO_NOTIFICATIONS_H

#include "../../native-observation.h"

#include <windows.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>

#include <atomic>

namespace XOS::Platform::Internal {

/**
 * @brief Bridges WASAPI endpoint callbacks to the status worker's wake signals.
 */
class WindowsAudioNotifications final : public IAudioEndpointVolumeCallback,
                                        public IMMNotificationClient {
public:

    /**
     * @brief Stores the signal callback used by the COM endpoint listeners.
     * @param signal Callback that wakes the associated status worker.
     */
    explicit WindowsAudioNotifications(SignalStatus signal) : signal_(std::move(signal)) {
    }

    /**
     * @brief Retains the callback object for a COM client.
     * @return Reference count after the retain.
     */
    ULONG STDMETHODCALLTYPE AddRef() override {
        return ++references_;
    }

    /**
     * @brief Releases a reference and destroys the object after the final release.
     * @return Remaining reference count.
     */
    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = --references_;
        if (!remaining) {
            delete this;
        }
        return remaining;
    }

    /**
     * @brief Returns a retained pointer to one of the two callback interfaces.
     * @param iid COM interface the client requests.
     * @param result Writable pointer that receives the interface on success.
     * @return COM status for the query.
     */
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** result) override {
        if (!result) {
            return E_POINTER;
        }
        *result = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IAudioEndpointVolumeCallback)) {
            *result = static_cast<IAudioEndpointVolumeCallback*>(this);
        } else if (iid == __uuidof(IMMNotificationClient)) {
            *result = static_cast<IMMNotificationClient*>(this);
        } else {
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    /**
     * @brief Wakes the worker to read the current volume and mute state.
     * @return Success after scheduling the refresh.
     */
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) override {
        signal_(StatusSignal::REFRESH);
        return S_OK;
    }

    /**
     * @brief Reconfigures the listener when the default multimedia output changes.
     * @param flow Whether the changed endpoint is for capture or rendering.
     * @param role Endpoint role reported by WASAPI.
     * @return Success after handling or ignoring the notification.
     */
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && role == eMultimedia) {
            signal_(StatusSignal::RECONFIGURE);
        } else if (flow == eCapture && role == eMultimedia) {
            signal_(StatusSignal::REFRESH);
        }
        return S_OK;
    }

    /**
     * @brief Refreshes the inventory after an endpoint or jack changes state.
     * @return Success after scheduling a refresh.
     */
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override {
        signal_(StatusSignal::REFRESH);
        return S_OK;
    }

    /**
     * @brief Refreshes the inventory when a new endpoint appears.
     * @return Success after scheduling a refresh.
     */
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override {
        signal_(StatusSignal::REFRESH);
        return S_OK;
    }

    /**
     * @brief Refreshes the inventory when an endpoint disappears.
     * @return Success after scheduling a refresh.
     */
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override {
        signal_(StatusSignal::REFRESH);
        return S_OK;
    }

    /**
     * @brief Refreshes endpoint metadata independently of volume callbacks.
     * @return Success after scheduling a refresh.
     */
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override {
        signal_(StatusSignal::REFRESH);
        return S_OK;
    }

private:

    // COM can retain the callback from a different thread. The immutable signal only wakes a
    // worker.
    std::atomic<ULONG> references_{1};
    SignalStatus       signal_;
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_WINDOWS_AUDIO_NOTIFICATIONS_H
