/**
 * @file audio-observation.mm
 * @brief Bridges macOS audio notifications to the status worker.
 */

#include "observation.h"

#include <array>
#include <mutex>

namespace XOS::Platform::Internal {

/**
 * @brief Observes the default audio device and rebinds when the route changes.
 */
class MacAudioObservation final {
public:

    /**
     * @brief Attaches CoreAudio callbacks for default-device and output-level changes.
     * @param signal Callback that wakes the owning event worker.
     * @return The owning observation token, or null if native registration failed.
     */
    static std::shared_ptr<MacAudioObservation> Start(SignalStatus signal) {
        auto watch = std::shared_ptr<MacAudioObservation>(new MacAudioObservation());
        std::weak_ptr<MacAudioObservation> weak = watch;
        watch->route_callback_                  = ^(UInt32, const AudioObjectPropertyAddress*) {
          if (const auto current = weak.lock()) {
              current->BindOutput();
              signal(StatusSignal::REFRESH);
          }
        };
        watch->level_callback_ = ^(UInt32, const AudioObjectPropertyAddress*) {
          signal(StatusSignal::REFRESH);
        };
        if (AudioObjectAddPropertyListenerBlock(
                kAudioObjectSystemObject, &route_, watch->queue_, watch->route_callback_) !=
            noErr) {
            return nullptr;
        }
        watch->started_ = true;
        watch->BindOutput();
        return watch;
    }

    /**
     * @brief Unregisters route and property callbacks before releasing the observer.
     */
    ~MacAudioObservation() {
        if (started_) {
            AudioObjectRemovePropertyListenerBlock(
                kAudioObjectSystemObject, &route_, queue_, route_callback_);
        }
        Unbind();
    }

private:

    /**
     * @brief Detaches the property callbacks associated with the previous output device.
     */
    void Unbind() {
        for (std::size_t i = 0; i < address_count_; ++i) {
            AudioObjectRemovePropertyListenerBlock(
                device_, &addresses_[i], queue_, level_callback_);
        }
        address_count_ = 0;
    }

    /**
     * @brief Rebinds volume and mute notifications after the default output changes.
     */
    void BindOutput() {
        std::lock_guard lock(mutex_);
        const auto      device = MacDefaultAudioOutput();
        if (device_ == device && address_count_ != 0) {
            return;
        }
        Unbind();
        device_ = device;
        if (device_ == kAudioObjectUnknown) {
            return;
        }
        for (const auto& address : {MacVolumeAddress(device_), MacMuteAddress()}) {
            if (AudioObjectHasProperty(device_, &address) &&
                AudioObjectAddPropertyListenerBlock(device_, &address, queue_, level_callback_) ==
                    noErr) {
                addresses_[address_count_++] = address;
            }
        }
    }

    static constexpr AudioObjectPropertyAddress route_{
        kAudioHardwarePropertyDefaultOutputDevice,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain};
    std::mutex                       mutex_;
    dispatch_queue_t                 queue_ = dispatch_get_global_queue(QOS_CLASS_UTILITY, 0);
    AudioObjectPropertyListenerBlock route_callback_;
    AudioObjectPropertyListenerBlock level_callback_;
    // At most two properties can be registered. Recording them cannot allocate.
    std::array<AudioObjectPropertyAddress, 2> addresses_{};
    std::size_t                               address_count_ = 0;
    AudioDeviceID                             device_        = kAudioObjectUnknown;
    bool                                      started_       = false;
};

/**
 * @brief Observes the default CoreAudio output and its volume and mute.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveMacAudio(SignalStatus signal) {
    auto audio = MacAudioObservation::Start(std::move(signal));
    return audio ? NativeObservation{ObservationSource::NATIVE_AND_SAMPLED, std::move(audio)}
                 : NativeObservation{};
}

}  // namespace XOS::Platform::Internal
