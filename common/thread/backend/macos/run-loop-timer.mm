/**
 * @file run-loop-timer.mm
 * @brief Creates the NSTimer used to wake the host run loop for Common deadlines.
 */

#include "run-loop-timer.h"

#import <Foundation/NSTimer.h>

namespace XOS::Common::Detail {

/**
 * @brief Retain a Foundation timer for registration in the owning run loop's common modes.
 * @param interval Positive repeating interval, in seconds.
 * @param fire Callback used by the Core Foundation adapter.
 * @param context Borrowed callback state valid until the timer is invalidated.
 * @return Retained timer or null if creation failed.
 */
CFRunLoopTimerRef
CreateMacRunLoopTimer(CFTimeInterval interval, CFRunLoopTimerCallBack fire, void* context) {
    @autoreleasepool {
        NSTimer* timer =
            [NSTimer timerWithTimeInterval:interval
                                   repeats:YES
                                     block:^(NSTimer* fired) {
                                       fire((__bridge CFRunLoopTimerRef)fired, context);
                                     }];
        const auto native = (__bridge CFRunLoopTimerRef)timer;
        if (native) {
            CFRetain(native);
        }
        return native;
    }
}

}  // namespace XOS::Common::Detail
