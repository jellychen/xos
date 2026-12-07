/**
 * @file audio-observation.cc
 * @brief Registers audio volume, mute, and default-device notifications.
 */

#include "observation.h"
#include "audio-notifications.h"
#include "com-apartment.h"
#include "com-pointer.h"

namespace XOS::Platform::Internal {

/**
 * @brief Owns the WASAPI notification and default endpoint registrations.
 */
class WindowsAudioObservation final {
public:

    /**
     * @brief Registers endpoint and volume callbacks for the default audio device.
     * @param signal Callback that wakes the owning event worker.
     * @return The owning observation token, or null if native registration failed.
     */
    static std::shared_ptr<WindowsAudioObservation> Start(SignalStatus signal) {
        auto watch = std::make_shared<WindowsAudioObservation>(std::move(signal));
        if (FAILED(watch->apartment_.initialized_)) {
            return nullptr;
        }
        const HRESULT created = CoCreateInstance(
            __uuidof(MMDeviceEnumerator),
            nullptr,
            CLSCTX_INPROC_SERVER,
            __uuidof(IMMDeviceEnumerator),
            reinterpret_cast<void**>(&watch->enumerator_.value_));
        if (FAILED(created)) {
            return nullptr;
        }
        watch->routes_ = SUCCEEDED(watch->enumerator_.value_->RegisterEndpointNotificationCallback(
            watch->callbacks_.value_));
        ComPointer<IMMDevice> device;
        if (SUCCEEDED(watch->enumerator_.value_->GetDefaultAudioEndpoint(
                eRender, eMultimedia, &device.value_)) &&
            SUCCEEDED(device.value_->Activate(
                __uuidof(IAudioEndpointVolume),
                CLSCTX_INPROC_SERVER,
                nullptr,
                reinterpret_cast<void**>(&watch->volume_.value_)))) {
            watch->volume_changes_ = SUCCEEDED(
                watch->volume_.value_->RegisterControlChangeNotify(watch->callbacks_.value_));
        }
        return watch->routes_ || watch->volume_changes_ ? watch : nullptr;
    }

    /**
     * @brief Owns a COM callback object for endpoint and level notifications.
     * @param signal Callback that wakes the owning event worker.
     */
    explicit WindowsAudioObservation(SignalStatus signal) {
        callbacks_.value_ = new WindowsAudioNotifications(std::move(signal));
    }

    /**
     * @brief Unregisters COM callbacks before releasing interfaces and ending the apartment.
     */
    ~WindowsAudioObservation() {
        if (volume_changes_) {
            volume_.value_->UnregisterControlChangeNotify(callbacks_.value_);
        }
        if (routes_) {
            enumerator_.value_->UnregisterEndpointNotificationCallback(callbacks_.value_);
        }
    }

private:

    // Declare the apartment first so it outlives every COM interface, including on exceptions.
    ComApartment                          apartment_{COINIT_MULTITHREADED};
    ComPointer<WindowsAudioNotifications> callbacks_;
    ComPointer<IMMDeviceEnumerator>       enumerator_;
    ComPointer<IAudioEndpointVolume>      volume_;
    bool                                  routes_         = false;
    bool                                  volume_changes_ = false;
};

/**
 * @brief Observes the WASAPI output device, volume and mute.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveWindowsAudio(SignalStatus signal) {
    auto watch = WindowsAudioObservation::Start(std::move(signal));
    return watch ? NativeObservation{ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)}
                 : NativeObservation{};
}

}  // namespace XOS::Platform::Internal
