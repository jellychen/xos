/**
 * @file apple-cameras.mm
 * @brief Reads camera availability and attachment notifications through AVFoundation.
 */

#include "backend-internal.h"
#include "peripheral-native.h"

#import <AVFoundation/AVFoundation.h>
#import <TargetConditionals.h>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Holds the notification tokens for one camera subscription.
 */
struct CameraObservation {
    /**
     * @brief Removes the device observers before releasing the worker callback.
     */
    ~CameraObservation() {
        auto* center = NSNotificationCenter.defaultCenter;
        for (id token in tokens_) {
            [center removeObserver:token];
        }
    }

    /** @brief Tokens returned by the local system notification center. */
    NSArray* tokens_;
};

}  // namespace

/**
 * @brief Checks whether the running system version exposes camera enumeration.
 * @param topic Status topic being checked.
 * @return True when the adapter can use the reader for that topic.
 */
bool SupportsAppleCameraStatus(StatusTopic topic) {
    if (topic != StatusTopic::CAMERAS) {
        return true;
    }
    if (@available(macOS 10.15, iOS 10.0, tvOS 17.0, visionOS 2.1, *)) {
        return true;
    }
    return false;
}

/**
 * @brief Discovers video capture devices without asking for capture permissions.
 * @return Camera identities or a platform support or authorization error.
 */
Result<CameraStatus> ReadNativeCameras() {
    if (@available(macOS 10.15, iOS 10.0, tvOS 17.0, visionOS 2.1, *)) {
        @autoreleasepool {
            auto* types =
                [NSMutableArray arrayWithObject:AVCaptureDeviceTypeBuiltInWideAngleCamera];
#if TARGET_OS_OSX
            if (@available(macOS 14.0, *)) {
                [types addObjectsFromArray:@[
                    AVCaptureDeviceTypeExternal,
                    AVCaptureDeviceTypeContinuityCamera
                ]];
            } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
                [types addObject:AVCaptureDeviceTypeExternalUnknown];
#pragma clang diagnostic pop
            }
#elif TARGET_OS_TV
            [types addObjectsFromArray:@[
                AVCaptureDeviceTypeExternal,
                AVCaptureDeviceTypeContinuityCamera
            ]];
#elif TARGET_OS_VISION
            [types addObject:AVCaptureDeviceTypeExternal];
#else
            [types addObject:AVCaptureDeviceTypeBuiltInTelephotoCamera];
            if (@available(iOS 13.0, *)) {
                [types addObject:AVCaptureDeviceTypeBuiltInUltraWideCamera];
            }
            if (@available(iOS 17.0, *)) {
                [types addObject:AVCaptureDeviceTypeExternal];
            }
#endif
            auto*        session = [AVCaptureDeviceDiscoverySession
                discoverySessionWithDeviceTypes:types
                                      mediaType:AVMediaTypeVideo
                                       position:AVCaptureDevicePositionUnspecified];
            CameraStatus snapshot;
            for (AVCaptureDevice* device in session.devices) {
                if (const auto* id = device.uniqueID.UTF8String) {
                    snapshot.device_ids_.emplace_back(id);
                }
            }
            if (snapshot.device_ids_.empty()) {
                const auto access =
                    [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo];
                if (access == AVAuthorizationStatusDenied ||
                    access == AVAuthorizationStatusRestricted) {
                    return Error{ErrorCode::PERMISSION_DENIED, "Camera discovery is restricted"};
                }
            }
            return snapshot;
        }
    }
    return Unsupported();
}

/**
 * @brief Uses system connect and disconnect notifications to refresh camera inventories.
 * @param signal Worker callback for requesting a refresh.
 * @return Registration token or an empty token on unsupported system versions.
 */
NativeObservation ObserveAppleCameras(SignalStatus signal) {
    if (@available(macOS 10.15, iOS 10.0, tvOS 17.0, visionOS 2.1, *)) {
        @autoreleasepool {
            auto  registration               = std::make_shared<CameraObservation>();
            auto* center                     = NSNotificationCenter.defaultCenter;
            void (^refresh)(NSNotification*) = ^(NSNotification*) {
              signal(StatusSignal::REFRESH);
            };
            id connected    = [center addObserverForName:AVCaptureDeviceWasConnectedNotification
                                               object:nil
                                                queue:nil
                                           usingBlock:refresh];
            id disconnected = [center addObserverForName:AVCaptureDeviceWasDisconnectedNotification
                                                  object:nil
                                                   queue:nil
                                              usingBlock:refresh];
            registration->tokens_ = @[ connected, disconnected ];
            return {ObservationSource::NATIVE_AND_SAMPLED, std::move(registration)};
        }
    }
    return {};
}

}  // namespace XOS::Platform::Internal
