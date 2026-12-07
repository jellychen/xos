/**
 * @file status.mm
 * @brief Connects tvOS clock, Bluetooth and application audio status to native notifications.
 */

#include "../../apple-audio-observation.h"
#include "../../apple-observation.h"
#include "../../apple-status.h"
#include "../../peripheral-native.h"

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Checks authorization for the radio access control available on Apple TV.
 * @param control System control to inspect.
 * @return Bluetooth access availability or unsupported for other controls.
 */
Availability TvControl(SystemControl control) {
    return control == SystemControl::REQUEST_BLUETOOTH_ACCESS ? AppleBluetoothAccess()
                                                              : Availability::UNSUPPORTED;
}

/**
 * @brief Identifies the status topics with native Apple TV notification sources.
 * @param topic Status topic proposed for subscription.
 * @return Native-assisted observation for supported topics, or the sampling default.
 */
ObservationSource TvObservationSource(StatusTopic topic) {
    switch (topic) {
    case StatusTopic::NETWORK_INTERFACES: return ObservationSource::NATIVE_AND_SAMPLED;
    case StatusTopic::CLOCK:
    case StatusTopic::BLUETOOTH:
    case StatusTopic::AUDIO:
    case StatusTopic::INPUT_DEVICES:
    case StatusTopic::CAMERAS:
    case StatusTopic::AUDIO_DEVICES: return ObservationSource::NATIVE_AND_SAMPLED;
    default:                         return ObservationSource::SAMPLED;
    }
}

/**
 * @brief Attaches the notification source used by a tvOS status subscription.
 * @param topic Status topic to observe.
 * @param signal Worker callback for requesting a new snapshot.
 * @return Owning native registration or an empty handle when observation is unavailable.
 */
NativeObservation TvObserve(StatusTopic topic, SignalStatus signal) {
    switch (topic) {
    case StatusTopic::NETWORK_INTERFACES: return ObserveAppleNetworkInterfaces(std::move(signal));
    case StatusTopic::CLOCK:         return ObserveAppleClock(std::move(signal));
    case StatusTopic::AUDIO:
    case StatusTopic::AUDIO_DEVICES: return ObserveAppleAudio(std::move(signal));
    case StatusTopic::CAMERAS:       return ObserveAppleCameras(std::move(signal));
    case StatusTopic::INPUT_DEVICES: return ObserveAppleInputDevices(std::move(signal));
    case StatusTopic::BLUETOOTH:
        return {TvObservationSource(topic), ListenForStatusSignals(topic, std::move(signal))};
    default: return {};
    }
}

}  // namespace

/**
 * @brief Exposes the snapshots and notifications supported by the native Apple TV runtime.
 * @return Process-lifetime adapter with null slots for unsupported operations.
 */
const StatusAdapter& NativeStatusAdapter() {
    static const StatusAdapter adapter{
        .clock_                    = AppleClockStatus,
        .bluetooth_                = AppleBluetoothStatus,
        .audio_                    = ReadAppleAudioStatus,
        .control_                  = TvControl,
        .request_bluetooth_access_ = RequestAppleBluetoothAccess,
        .status_source_            = TvObservationSource,
        .observe_                  = TvObserve,
        .audio_devices_            = ReadNativeAudioDevices,
        .supports_status_          = SupportsAppleCameraStatus,
        .cameras_                  = ReadNativeCameras,
        .input_devices_            = ReadNativeInputDevices,
        .network_interfaces_ = NativeNetworkInterfaceReader()};
    return adapter;
}

}  // namespace XOS::Platform::Internal
