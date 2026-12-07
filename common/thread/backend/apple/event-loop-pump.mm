/**
 * @file event-loop-pump.mm
 * @brief Drives a Core Foundation run loop and wakes it for cross-thread shutdown.
 */

#include "event-loop-pump.h"

#import <CoreFoundation/CoreFoundation.h>

#include <new>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Let an owned run-loop activation return after handling the stop signal.
 */
void HandleStopSource(void*) noexcept {
}

/**
 * @brief Stop the current activation if an inner loop already handled the wake signal.
 * @param context Borrowed shutdown flag.
 */
void CheckBeforeWait(CFRunLoopObserverRef, CFRunLoopActivity, void* context) noexcept {
    const auto& stopRequested = *static_cast<const std::atomic<bool>*>(context);
    if (stopRequested.load(std::memory_order_acquire)) {
        CFRunLoopStop(CFRunLoopGetCurrent());
    }
}

}  // namespace

/**
 * @brief Register one retained stop source in the default native mode.
 * @param owned Whether the source is needed for an owned loop.
 * @param stopRequested Flag published by the caller before it signals the source.
 */
AppleEventLoopPump::AppleEventLoopPump(bool owned, std::atomic<bool>& stopRequested)
    : stop_requested_(stopRequested) {
    if (owned) {
        CFRunLoopSourceContext context{};
        context.perform = HandleStopSource;
        source_         = CFRunLoopSourceCreate(nullptr, 0, &context);
        if (!source_) {
            throw std::bad_alloc();
        }
        CFRunLoopObserverContext observerContext{};
        observerContext.info = &stopRequested;
        observer_            = CFRunLoopObserverCreate(
            nullptr, kCFRunLoopBeforeWaiting, true, 0, CheckBeforeWait, &observerContext);
        if (!observer_) {
            CFRelease(source_);
            throw std::bad_alloc();
        }
        loop_ = CFRunLoopGetCurrent();
        CFRunLoopAddSource(loop_, source_, kCFRunLoopDefaultMode);
        CFRunLoopAddObserver(loop_, observer_, kCFRunLoopDefaultMode);
    }
}

/**
 * @brief Remove and release the stop source without stopping the native loop.
 */
AppleEventLoopPump::~AppleEventLoopPump() {
    if (source_) {
        CFRunLoopObserverInvalidate(observer_);
        CFRelease(observer_);
        CFRunLoopSourceInvalidate(source_);
        CFRelease(source_);
    }
}

/**
 * @brief Return to the owner after native events to observe pending shutdown.
 */
void AppleEventLoopPump::Run() const noexcept {
    // A version-zero source stays signaled if the request arrives before the native wait.
    constexpr CFTimeInterval kMaximumWait = 3600;
    while (!stop_requested_.load(std::memory_order_acquire)) {
        const auto status = CFRunLoopRunInMode(kCFRunLoopDefaultMode, kMaximumWait, true);
        if (status == kCFRunLoopRunStopped || status == kCFRunLoopRunFinished) {
            break;
        }
    }
}

/**
 * @brief Signal the source and interrupt an active native wait.
 */
void AppleEventLoopPump::Wake() const noexcept {
    CFRunLoopSourceSignal(source_);
    CFRunLoopWakeUp(loop_);
}

}  // namespace XOS::Common::Detail
