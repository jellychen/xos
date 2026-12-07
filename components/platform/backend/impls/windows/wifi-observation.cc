/**
 * @file wifi-observation.cc
 * @brief Observes Windows Native Wi-Fi link and adapter notifications.
 */

#include "observation.h"
#include "wlan-session.h"

namespace XOS::Platform::Internal {

/**
 * @brief Owns the Windows WLAN notification registration.
 */
class WindowsWifiObservation final {
public:

    /**
     * @brief Registers a WLAN callback, falling back to basic notification categories when
     * necessary.
     * @param signal Callback that wakes the owning event worker.
     * @return The owning observation token, or null if native registration failed.
     */
    static std::shared_ptr<WindowsWifiObservation> Start(SignalStatus signal) {
        auto  observation = std::make_shared<WindowsWifiObservation>(std::move(signal));
        DWORD version     = 0;
        if (WlanOpenHandle(2, nullptr, &version, &observation->session_.handle_) != ERROR_SUCCESS) {
            return nullptr;
        }
        auto result = WlanRegisterNotification(
            observation->session_.handle_,
            WLAN_NOTIFICATION_SOURCE_ACM | WLAN_NOTIFICATION_SOURCE_MSM,
            TRUE,
            &Receive,
            observation.get(),
            nullptr,
            nullptr);
        if (result != ERROR_SUCCESS) {
            result = WlanRegisterNotification(
                observation->session_.handle_,
                WLAN_NOTIFICATION_SOURCE_ACM,
                TRUE,
                &Receive,
                observation.get(),
                nullptr,
                nullptr);
        }
        if (result != ERROR_SUCCESS) {
            return nullptr;
        }
        observation->started_ = true;
        return observation;
    }

    /**
     * @brief Stores the worker callback before registering with the WLAN service.
     * @param signal Callback that wakes the owning event worker.
     */
    explicit WindowsWifiObservation(SignalStatus signal) : signal_(std::move(signal)) {
    }

    /**
     * @brief Stops WLAN callbacks before the owned session handle closes.
     */
    ~WindowsWifiObservation() {
        if (started_) {
            WlanRegisterNotification(
                session_.handle_,
                WLAN_NOTIFICATION_SOURCE_NONE,
                TRUE,
                nullptr,
                nullptr,
                nullptr,
                nullptr);
        }
    }

private:

    static void WINAPI Receive(PWLAN_NOTIFICATION_DATA, PVOID context) {
        static_cast<WindowsWifiObservation*>(context)->signal_(StatusSignal::REFRESH);
    }

    SignalStatus signal_;
    WlanSession  session_;
    bool         started_ = false;
};

/**
 * @brief Observes radio and connection changes reported by Native Wi-Fi.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveWindowsWifi(SignalStatus signal) {
    auto watch = WindowsWifiObservation::Start(std::move(signal));
    return watch ? NativeObservation{ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)}
                 : NativeObservation{};
}

}  // namespace XOS::Platform::Internal
