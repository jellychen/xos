/**
 * @file apple-audio-observation.mm
 * @brief Observes AVAudioSession output volume and route updates.
 */

#include "apple-audio-observation.h"
#include "apple-observation.h"

#import <AVFoundation/AVFoundation.h>

#include <cmath>

namespace {

// Identify observations installed by this adapter independently of the property name.
char volumeContext;

}  // namespace

/**
 * @brief Relays AVAudioSession volume changes to a single status subscription.
 */
@interface NXRPlatformVolumeObserver : NSObject {
@public
    XOS::Platform::Internal::SignalStatus signal_;
}
@end

@implementation NXRPlatformVolumeObserver

/**
 * @brief Refreshes the session volume snapshot after a KVO notification.
 * @param keyPath Observed AVAudioSession property key path.
 * @param object Observed AVAudioSession object.
 * @param change KVO change dictionary provided by Foundation.
 * @param context Context associated with the current platform callback.
 */
- (void)observeValueForKeyPath:(NSString*)keyPath
                      ofObject:(id)object
                        change:(NSDictionary<NSKeyValueChangeKey, id>*)change
                       context:(void*)context {
    if (context != &volumeContext) {
        [super observeValueForKeyPath:keyPath ofObject:object change:change context:context];
        return;
    }
    signal_(XOS::Platform::Internal::StatusSignal::REFRESH);
}

@end

namespace XOS::Platform::Internal {

/**
 * @brief Owns AVAudioSession route and volume notification tokens.
 */
struct AppleAudioObservation {
    AVAudioSession*            session_  = AVAudioSession.sharedInstance;
    NXRPlatformVolumeObserver* observer_ = [NXRPlatformVolumeObserver new];
    FoundationObservation      notifications_;
    bool                       volume_registered_ = false;

    /**
     * @brief Attempts independent AVAudioSession volume and route registrations.
     * @param signal Callback that wakes the owning event worker.
     * @return True when at least one notification can wake the worker.
     */
    bool Start(SignalStatus signal) {
        if (!session_ || !observer_) {
            return false;
        }
        observer_->signal_   = signal;
        bool routeRegistered = false;
        @try {
            routeRegistered = notifications_.Add(
                AVAudioSessionRouteChangeNotification, session_, std::move(signal));
        } @catch (NSException*) {
            // Route status can still be sampled if Foundation rejects the token.
        } @
        try {
            [session_ addObserver:observer_
                       forKeyPath:@"outputVolume"
                          options:NSKeyValueObservingOptionNew
                          context:&volumeContext];
            volume_registered_ = true;
        } @catch (NSException*) {
            // Keep the route observer and sample volume if KVO is unavailable.
        }
        return routeRegistered || volume_registered_;
    }

    /**
     * @brief Unregisters the KVO listener before releasing its Objective-C target.
     */
    ~AppleAudioObservation() {
        @autoreleasepool {
            if (volume_registered_) {
                @try {
                    [session_ removeObserver:observer_
                                  forKeyPath:@"outputVolume"
                                     context:&volumeContext];
                } @catch (NSException*) {
                    // Foundation can reject a registration already removed by session teardown.
                }
            }
        }
    }
};

/**
 * @brief Reads the current AVAudioSession output volume and route.
 * @return Output audio state or an error obtaining the session.
 */
Result<AudioStatus> ReadAppleAudioStatus() {
    @autoreleasepool {
        AVAudioSession* session = AVAudioSession.sharedInstance;
        if (!session) {
            return Unavailable("The application audio session is unavailable");
        }
        AudioStatus audio;
        const auto  volume = session.outputVolume;
        if (volume >= 0 && volume <= 1) {
            audio.volume_percent_ = ValidPercent(std::lround(volume * 100));
        }
        NSString* output = session.currentRoute.outputs.firstObject.portName;
        if (output.UTF8String) {
            audio.output_ = output.UTF8String;
        }
        return audio;
    }
}

/**
 * @brief Observes AVAudioSession output volume and route changes.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveAppleAudio(SignalStatus signal) {
    @autoreleasepool {
        auto watch = std::make_shared<AppleAudioObservation>();
        return watch->Start(std::move(signal))
                   ? NativeObservation{ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)}
                   : NativeObservation{};
    }
}

}  // namespace XOS::Platform::Internal
