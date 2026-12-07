/**
 * @file radio-observation.cc
 * @brief Observes Bluetooth radio power through Windows Runtime.
 */

#include "observation.h"

#if defined(_MSC_VER) && __has_include(<winrt/Windows.Devices.Radios.h>)
#define NXR_WINDOWS_RADIOS
#include <winrt/Windows.Devices.Radios.h>
#include <winrt/Windows.Foundation.Collections.h>
#endif

namespace XOS::Platform::Internal {

#ifdef NXR_WINDOWS_RADIOS
/**
 * @brief Owns a WinRT Bluetooth StateChanged event registration.
 */
class WindowsRadioObservation final {
public:

    static std::shared_ptr<WindowsRadioObservation> Start(SignalStatus signal) {
        auto watch = std::make_shared<WindowsRadioObservation>();
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            watch->apartment_ = true;
            using namespace winrt::Windows::Devices::Radios;
            for (const auto& radio : Radio::GetRadiosAsync().get()) {
                if (radio.Kind() == RadioKind::Bluetooth) {
                    watch->radio_ = radio;
                    watch->token_ =
                        radio.StateChanged([signal = std::move(signal)](const Radio&, const auto&) {
                            signal(StatusSignal::REFRESH);
                        });
                    return watch;
                }
            }
        } catch (const winrt::hresult_error&) {
        }
        return nullptr;
    }

    ~WindowsRadioObservation() {
        try {
            if (radio_ && token_) {
                radio_.StateChanged(*token_);
            }
        } catch (const winrt::hresult_error&) {
        }
        radio_ = nullptr;
        if (apartment_) {
            winrt::uninit_apartment();
        }
    }

private:

    winrt::Windows::Devices::Radios::Radio radio_{nullptr};
    std::optional<winrt::event_token>      token_;
    bool                                   apartment_ = false;
};

NativeObservation ObserveWindowsRadio(SignalStatus signal) {
    auto watch = WindowsRadioObservation::Start(std::move(signal));
    return watch ? NativeObservation{ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)}
                 : NativeObservation{};
}
#else

/**
 * @brief Observes Bluetooth radio state when the WinRT SDK is available.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveWindowsRadio(SignalStatus) {
    return {};
}
#endif

}  // namespace XOS::Platform::Internal
