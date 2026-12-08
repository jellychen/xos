/**
 * @file input-method.mm
 * @brief Reads and observes the selected Text Input Sources keyboard source on macOS.
 */

#include "input-method.h"
#include "../../status-internal.h"

#import <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

/**
 * @brief Retains a worker wake callback while the distributed notification is registered.
 */
@interface NXRPlatformInputMethodObserver : NSObject {
@public
    XOS::Platform::Internal::SignalStatus signal_;
}
@end

@implementation NXRPlatformInputMethodObserver

/**
 * @brief Requests a fresh snapshot after the input source changes.
 * @param notification Notification delivered by Text Input Sources.
 */
- (void)InputMethodChanged:(NSNotification*)notification {
    (void)notification;
    signal_(XOS::Platform::Internal::StatusSignal::REFRESH);
}

@end

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Copies an optional TIS string property into portable UTF-8 storage.
 * @param source Selected keyboard source that owns the property.
 * @param key Text Input Sources string property key.
 * @return UTF-8 value or an empty string when the property is absent.
 */
std::string ReadSourceString(TISInputSourceRef source, CFStringRef key) {
    const auto* value = (__bridge NSString*)TISGetInputSourceProperty(source, key);
    const auto* text  = value.UTF8String;
    return text ? text : "";
}

/**
 * @brief Reads one coherent input source snapshot on the Cocoa main thread.
 * @return Selected source or an error when it cannot be identified.
 */
Result<InputMethodStatus> ReadSelectedSource() {
    const auto source = TISCopyCurrentKeyboardInputSource();
    if (!source) {
        return Unavailable("No macOS keyboard input source is selected");
    }
    InputMethodStatus status{
        .id_      = ReadSourceString(source, kTISPropertyInputSourceID),
        .mode_id_ = ReadSourceString(source, kTISPropertyInputModeID),
        .name_    = ReadSourceString(source, kTISPropertyLocalizedName)};
    CFRelease(source);
    if (status.id_.empty()) {
        return Unavailable("The selected macOS keyboard input source has no identifier");
    }
    return status;
}

}  // namespace

/**
 * @brief Reads TIS state on the main thread with a bounded wait for background callers.
 * @return Selected source or an error when the main queue cannot serve the read.
 */
Result<InputMethodStatus> ReadMacInputMethod() {
    if (NSThread.isMainThread) {
        return ReadSelectedSource();
    }
    // A host can block the main thread while cancelling or querying other work.
    const auto done = dispatch_semaphore_create(0);
    __block Result<InputMethodStatus> result;
    const auto                        request = dispatch_block_create(dispatch_block_flags_t{}, ^{
      result = ReadSelectedSource();
      dispatch_semaphore_signal(done);
    });
    dispatch_async(dispatch_get_main_queue(), request);
    // Keep an in-flight read shorter than the normal cancellation drain budget.
    constexpr std::int64_t kMainQueueTimeout = 500 * NSEC_PER_MSEC;
    if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, kMainQueueTimeout)) != 0) {
        dispatch_block_cancel(request);
        return Unavailable("The main queue did not service the macOS input source query");
    }
    return std::move(result);
}

/**
 * @brief Watches the TIS distributed selection notification and backs it with sampled reads.
 * @param signal Callback that wakes the owning subscription.
 * @return Registration that removes the observer before releasing its callback.
 */
NativeObservation ObserveMacInputMethod(SignalStatus signal) {
    @autoreleasepool {
        auto* center      = NSDistributedNotificationCenter.defaultCenter;
        auto* observer    = [NXRPlatformInputMethodObserver new];
        observer->signal_ = std::move(signal);
        auto token = std::shared_ptr<void>((__bridge void*)observer, [center, observer](void*) {
            @autoreleasepool {
                [center
                    removeObserver:observer
                              name:(__bridge NSString*)kTISNotifySelectedKeyboardInputSourceChanged
                            object:nil];
            }
        });
        [center addObserver:observer
                      selector:@selector(InputMethodChanged:)
                          name:(__bridge NSString*)kTISNotifySelectedKeyboardInputSourceChanged
                        object:nil
            suspensionBehavior:NSNotificationSuspensionBehaviorDeliverImmediately];
        return {ObservationSource::NATIVE_AND_SAMPLED, std::move(token)};
    }
}

}  // namespace XOS::Platform::Internal
