/**
 * @file apple-mobile-audio-devices.mm
 * @brief Reads the headphone and microphone endpoints exposed to the mobile audio session.
 */

#include "peripheral-native.h"

#import <AVFoundation/AVFoundation.h>

namespace XOS::Platform::Internal {

/**
 * @brief Reports the application audio route and available microphone ports.
 * @return Session-scoped inventory with input availability independent of active routing.
 */
Result<AudioDevicesStatus> ReadNativeAudioDevices() {
    @autoreleasepool {
        AVAudioSession*                 session = AVAudioSession.sharedInstance;
        AVAudioSessionRouteDescription* route   = session.currentRoute;
        AudioDevicesStatus              snapshot{.application_scope_ = true};
        for (AVAudioSessionPortDescription* output in route.outputs) {
            NSString*   type    = output.portType;
            const char* uid     = output.UID.UTF8String;
            const bool  speaker = [type isEqualToString:AVAudioSessionPortBuiltInSpeaker] ||
                                 [type isEqualToString:AVAudioSessionPortBuiltInReceiver];
            const bool headphones = [type isEqualToString:AVAudioSessionPortHeadphones] ||
                                    [type isEqualToString:AVAudioSessionPortBluetoothHFP] ||
                                    [type isEqualToString:AVAudioSessionPortBluetoothLE];
            if (uid && (speaker || headphones)) {
                snapshot.devices_.push_back(
                    {.id_        = std::string(uid) + ":out",
                     .kind_      = speaker ? AudioDeviceKind::SPEAKER : AudioDeviceKind::HEADPHONES,
                     .connected_ = true,
                     .active_    = true,
                     .built_in_  = speaker});
            }
        }
        NSArray<AVAudioSessionPortDescription*>* available = session.availableInputs;
        for (AVAudioSessionPortDescription* input in (available.count ? available : route.inputs)) {
            NSString*   type    = input.portType;
            const bool  builtIn = [type isEqualToString:AVAudioSessionPortBuiltInMic];
            const char* uid     = input.UID.UTF8String;
            if (!uid || (!builtIn && ![type isEqualToString:AVAudioSessionPortHeadsetMic] &&
                         ![type isEqualToString:AVAudioSessionPortBluetoothHFP] &&
                         ![type isEqualToString:AVAudioSessionPortUSBAudio])) {
                continue;
            }
            bool active = false;
            for (AVAudioSessionPortDescription* routed in route.inputs) {
                active |= [routed.UID isEqualToString:input.UID];
            }
            snapshot.devices_.push_back(
                {.id_        = std::string(uid) + ":in",
                 .kind_      = AudioDeviceKind::MICROPHONE,
                 .connected_ = true,
                 .active_    = active,
                 .built_in_  = builtIn});
        }
        return snapshot;
    }
}

}  // namespace XOS::Platform::Internal
