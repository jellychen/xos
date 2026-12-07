/**
 * @file apple-mobile-input-devices.mm
 * @brief Enumerates input accessories exposed by the Apple Game Controller framework.
 */

#include "peripheral-native.h"

#import <GameController/GameController.h>
#import <TargetConditionals.h>
#import <objc/runtime.h>

namespace XOS::Platform::Internal {
namespace {

char kDeviceIdentity;

/**
 * @brief Associates an opaque identifier with the framework object's connection lifetime.
 * @param device Framework accessory representing an active connection.
 * @return Stable identity for this object until the framework releases it.
 */
std::string DeviceIdentity(id<GCDevice> device) {
    @synchronized(device) {
        NSString* value = objc_getAssociatedObject(device, &kDeviceIdentity);
        if (!value) {
            value = NSUUID.UUID.UUIDString;
            objc_setAssociatedObject(
                device, &kDeviceIdentity, value, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        }
        return value.UTF8String;
    }
}

/**
 * @brief Owns the native accessory notification registrations for a status subscription.
 */
struct InputObservation {
    /**
     * @brief Removes each registered notification when the subscription releases its token.
     */
    ~InputObservation() {
        for (id token in tokens_) {
            [NSNotificationCenter.defaultCenter removeObserver:token];
        }
    }

    /** @brief Worker notification tokens registered on the default center. */
    NSMutableArray* tokens_ = [NSMutableArray new];
};

}  // namespace

/**
 * @brief Reads supported Apple mobile input accessory roles.
 * @return Devices visible to the application and the roles covered by the framework.
 */
Result<InputDevicesStatus> ReadNativeInputDevices() {
    @autoreleasepool {
        InputDevicesStatus snapshot{.supported_kinds_ = {InputDeviceKind::GAMEPAD}};
        for (GCController* controller in GCController.controllers) {
            // Media remotes are exposed by the same API and have no extended gamepad profile.
            if (controller.extendedGamepad) {
                const char* name = controller.vendorName.UTF8String;
                snapshot.devices_.push_back(
                    {DeviceIdentity(controller), name ? name : "", InputDeviceKind::GAMEPAD});
            }
        }
        if (@available(iOS 14.0, tvOS 14.0, visionOS 1.0, *)) {
            snapshot.supported_kinds_.push_back(InputDeviceKind::KEYBOARD);
            if (GCKeyboard* keyboard = GCKeyboard.coalescedKeyboard) {
                const char* name = keyboard.vendorName.UTF8String;
                snapshot.devices_.push_back(
                    {DeviceIdentity(keyboard), name ? name : "", InputDeviceKind::KEYBOARD});
            }
#if !TARGET_OS_TV
            snapshot.supported_kinds_.push_back(InputDeviceKind::MOUSE);
            for (GCMouse* mouse in GCMouse.mice) {
                const char* name = mouse.vendorName.UTF8String;
                snapshot.devices_.push_back(
                    {DeviceIdentity(mouse), name ? name : "", InputDeviceKind::MOUSE});
            }
#endif
        }
        return snapshot;
    }
}

/**
 * @brief Refreshes the inventory when a supported Apple accessory connects or disconnects.
 * @param signal Worker notification function.
 * @return Registration token that owns the platform observers.
 */
NativeObservation ObserveAppleInputDevices(SignalStatus signal) {
    @autoreleasepool {
        auto            observation = std::make_shared<InputObservation>();
        NSMutableArray* names       = [NSMutableArray arrayWithArray:@[
            GCControllerDidConnectNotification,
            GCControllerDidDisconnectNotification
        ]];
        if (@available(iOS 14.0, tvOS 14.0, visionOS 1.0, *)) {
            [names addObjectsFromArray:@[
                GCKeyboardDidConnectNotification,
                GCKeyboardDidDisconnectNotification
            ]];
#if !TARGET_OS_TV
            [names addObjectsFromArray:@[
                GCMouseDidConnectNotification,
                GCMouseDidDisconnectNotification
            ]];
#endif
        }
        for (NSNotificationName name in names) {
            id token = [NSNotificationCenter.defaultCenter addObserverForName:name
                                                                       object:nil
                                                                        queue:nil
                                                                   usingBlock:^(NSNotification*) {
                                                                     signal(StatusSignal::REFRESH);
                                                                   }];
            [observation->tokens_ addObject:token];
        }
        return {ObservationSource::NATIVE_AND_SAMPLED, std::move(observation)};
    }
}

}  // namespace XOS::Platform::Internal
