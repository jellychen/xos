/**
 * @file audio-devices.mm
 * @brief Inspects CoreAudio endpoint, jack and default-device state.
 */

#include "../../backend-internal.h"
#include "../../peripheral-native.h"

#import <CoreAudio/CoreAudio.h>
#import <IOKit/audio/IOAudioTypes.h>

#include <algorithm>
#include <utility>

namespace XOS::Platform::Internal {
namespace {

// HAL property addresses use the main element unless they refer to an individual channel.
constexpr auto kGlobal = kAudioObjectPropertyScopeGlobal;
constexpr auto kInput  = kAudioDevicePropertyScopeInput;
constexpr auto kOutput = kAudioDevicePropertyScopeOutput;

/**
 * @brief Reads a fixed-size property when the device implements it.
 * @param object HAL object to inspect.
 * @param selector Property to query.
 * @param scope Input, output, or global scope.
 * @return Property value or an empty optional when the driver does not supply it.
 */
std::optional<UInt32> ReadProperty(
    AudioObjectID               object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope    scope) {
    const AudioObjectPropertyAddress address{selector, scope, kAudioObjectPropertyElementMain};
    UInt32                           value = 0;
    UInt32                           size  = sizeof(value);
    if (!AudioObjectHasProperty(object, &address) ||
        AudioObjectGetPropertyData(object, &address, 0, nullptr, &size, &value) != noErr ||
        size != sizeof(value)) {
        return std::nullopt;
    }
    return value;
}

/**
 * @brief Reads a device, stream, or data-source list from the HAL.
 * @param object HAL object to inspect.
 * @param selector List property to query.
 * @param scope Input, output, or global scope.
 * @return Property list or an empty optional on failure.
 */
std::optional<std::vector<UInt32>> ReadList(
    AudioObjectID               object,
    AudioObjectPropertySelector selector,
    AudioObjectPropertyScope    scope) {
    const AudioObjectPropertyAddress address{selector, scope, kAudioObjectPropertyElementMain};
    UInt32                           bytes = 0;
    if (AudioObjectGetPropertyDataSize(object, &address, 0, nullptr, &bytes) != noErr ||
        bytes % sizeof(UInt32) != 0 || bytes > 64 * 1024) {
        return std::nullopt;
    }
    std::vector<UInt32> values(bytes / sizeof(UInt32));
    if (bytes != 0 &&
        AudioObjectGetPropertyData(object, &address, 0, nullptr, &bytes, values.data()) != noErr) {
        return std::nullopt;
    }
    values.resize(bytes / sizeof(UInt32));
    return values;
}

/**
 * @brief Adds one endpoint direction using HAL stream terminals and known jack data sources.
 * @param snapshot Destination inventory.
 * @param device Native device identifier.
 * @param kind Kind of endpoint in this direction.
 * @param defaultDevice Current system default for the direction, if reported.
 */
void AppendDevice(
    AudioDevicesStatus&   snapshot,
    AudioDeviceID         device,
    AudioDeviceKind       kind,
    std::optional<UInt32> defaultDevice) {
    const bool headphones = kind == AudioDeviceKind::HEADPHONES;
    const bool speaker    = kind == AudioDeviceKind::SPEAKER;
    const auto scope      = kind == AudioDeviceKind::MICROPHONE ? kInput : kOutput;
    const auto sources    = ReadList(device, kAudioDevicePropertyDataSources, scope);
    const auto selected   = ReadProperty(device, kAudioDevicePropertyDataSource, scope);
    const auto jack       = ReadProperty(device, kAudioDevicePropertyJackIsConnected, scope);
    const auto transport  = ReadProperty(device, kAudioDevicePropertyTransportType, kGlobal);
    const auto streams    = ReadList(device, kAudioDevicePropertyStreams, scope);
    const auto sourceId   = speaker      ? kIOAudioOutputPortSubTypeInternalSpeaker
                            : headphones ? kIOAudioOutputPortSubTypeHeadphones
                                         : kIOAudioInputPortSubTypeExternalMicrophone;
    const bool jackPort   = selected == sourceId ||
                          (sources && std::ranges::find(*sources, sourceId) != sources->end());
    bool typedStream = false;
    bool headsetMic  = false;
    if (streams) {
        for (const auto stream : *streams) {
            const auto terminal = ReadProperty(stream, kAudioStreamPropertyTerminalType, kGlobal);
            headsetMic |= terminal == kAudioStreamTerminalTypeHeadsetMicrophone;
            if (speaker) {
                typedStream |= terminal == kAudioStreamTerminalTypeSpeaker ||
                               terminal == kAudioStreamTerminalTypeReceiverSpeaker ||
                               terminal == kAudioStreamTerminalTypeLFESpeaker;
            } else {
                typedStream |= headphones
                                   ? terminal == kAudioStreamTerminalTypeHeadphones
                                   : terminal == kAudioStreamTerminalTypeMicrophone ||
                                         terminal == kAudioStreamTerminalTypeHeadsetMicrophone;
            }
        }
    }
    if (!typedStream && !jackPort) {
        return;
    }
    AudioDevice endpoint{
        .id_   = std::to_string(device) + (speaker      ? ":speaker"
                                           : headphones ? ":out"
                                                        : ":in"),
        .kind_ = kind};
    if (!speaker && jack && (jackPort || headphones || headsetMic)) {
        endpoint.connected_ = *jack != 0;
    } else if (!jackPort || selected == sourceId) {
        endpoint.connected_ = true;
    }
    if (defaultDevice) {
        endpoint.active_ = *defaultDevice == device && (!jackPort || selected == sourceId);
    }
    if ((!speaker && jackPort) || headsetMic || headphones) {
        endpoint.built_in_ = false;
    } else if (transport && *transport != kAudioDeviceTransportTypeUnknown) {
        endpoint.built_in_ = *transport == kAudioDeviceTransportTypeBuiltIn;
    }
    snapshot.devices_.push_back(std::move(endpoint));
    // A shared analog input can switch between its internal and headset microphone.
    if (jackPort && kind == AudioDeviceKind::MICROPHONE && sources &&
        std::ranges::find(*sources, kIOAudioInputPortSubTypeInternalMicrophone) != sources->end()) {
        snapshot.devices_.push_back(
            {.id_        = std::to_string(device) + ":internal",
             .kind_      = kind,
             .connected_ = true,
             .active_    = defaultDevice && selected
                               ? std::optional<bool>(
                                  *defaultDevice == device &&
                                  *selected == kIOAudioInputPortSubTypeInternalMicrophone)
                               : std::nullopt,
             .built_in_  = true});
    }
}

/**
 * @brief Owns HAL property listeners for hardware, route and known jack changes.
 */
class AudioDeviceObservation final {
public:

    /**
     * @brief Creates a callback whose only action is waking the portable worker.
     * @param signal Worker wake callback.
     */
    explicit AudioDeviceObservation(SignalStatus signal)
        : callback_(^(UInt32, const AudioObjectPropertyAddress*) {
            signal(StatusSignal::REFRESH);
          }) {
    }

    /**
     * @brief Removes the callbacks registered for this subscription.
     */
    ~AudioDeviceObservation() {
        for (const auto& [object, address] : listeners_) {
            AudioObjectRemovePropertyListenerBlock(object, &address, queue_, callback_);
        }
    }

    /**
     * @brief Attaches a listener if the native object supplies the property.
     * @param object CoreAudio object whose property should be watched.
     * @param selector Property to observe.
     * @param scope Input, output or global scope.
     */
    void Add(
        AudioObjectID               object,
        AudioObjectPropertySelector selector,
        AudioObjectPropertyScope    scope) {
        const AudioObjectPropertyAddress address{selector, scope, kAudioObjectPropertyElementMain};
        listeners_.emplace_back(object, address);
        if (!AudioObjectHasProperty(object, &address) ||
            AudioObjectAddPropertyListenerBlock(object, &address, queue_, callback_) != noErr) {
            listeners_.pop_back();
        }
    }

    /**
     * @brief Checks whether any native property accepted a callback.
     * @return True when at least one property can wake the status worker.
     */
    bool Active() const {
        return !listeners_.empty();
    }

private:

    // Registrations share one callback and the system's utility queue.
    dispatch_queue_t                 queue_ = dispatch_get_global_queue(QOS_CLASS_UTILITY, 0);
    AudioObjectPropertyListenerBlock callback_;
    std::vector<std::pair<AudioObjectID, AudioObjectPropertyAddress>> listeners_;
};

}  // namespace

/**
 * @brief Inspects the current headphone and microphone endpoints in the HAL.
 * @return Reported device inventory or an error enumerating the HAL.
 */
Result<AudioDevicesStatus> ReadNativeAudioDevices() {
    const auto devices = ReadList(kAudioObjectSystemObject, kAudioHardwarePropertyDevices, kGlobal);
    if (!devices) {
        return Unavailable("CoreAudio could not enumerate audio devices");
    }
    const auto output =
        ReadProperty(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, kGlobal);
    const auto input =
        ReadProperty(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultInputDevice, kGlobal);
    AudioDevicesStatus snapshot;
    for (const auto device : *devices) {
        AppendDevice(snapshot, device, AudioDeviceKind::HEADPHONES, output);
        AppendDevice(snapshot, device, AudioDeviceKind::SPEAKER, output);
        AppendDevice(snapshot, device, AudioDeviceKind::MICROPHONE, input);
    }
    return snapshot;
}

/**
 * @brief Wakes the status worker on HAL device, default route and jack changes.
 * @param signal Worker wake callback.
 * @return Owning native subscription with sampling for unsupported jack notifications.
 */
NativeObservation ObserveNativeAudioDevices(SignalStatus signal) {
    auto observer = std::make_shared<AudioDeviceObservation>(std::move(signal));
    for (const auto selector :
         {kAudioHardwarePropertyDevices,
          kAudioHardwarePropertyDefaultOutputDevice,
          kAudioHardwarePropertyDefaultInputDevice}) {
        observer->Add(kAudioObjectSystemObject, selector, kGlobal);
    }
    if (const auto devices =
            ReadList(kAudioObjectSystemObject, kAudioHardwarePropertyDevices, kGlobal)) {
        for (const auto device : *devices) {
            for (const auto scope : {kInput, kOutput}) {
                observer->Add(device, kAudioDevicePropertyJackIsConnected, scope);
                observer->Add(device, kAudioDevicePropertyDataSource, scope);
            }
        }
    }
    return observer->Active() ? NativeObservation{ObservationSource::NATIVE_AND_SAMPLED, observer}
                              : NativeObservation{};
}

}  // namespace XOS::Platform::Internal
