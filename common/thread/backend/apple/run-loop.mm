/**
 * @file run-loop.mm
 * @brief Uses a Core Foundation source and reusable timer to dispatch Common tasks.
 */

#include "run-loop.h"
#include "../../sequence-token.h"
#include "../../../diagnostics/check.h"
#include "../../../diagnostics/log.h"
#include "../../../functional/scope-exit.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <new>
#include <optional>
#include <utility>

#import <CoreFoundation/CoreFoundation.h>
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#include "../macos/run-loop-timer.h"
#endif

namespace XOS::Common {
namespace {

/**
 * @brief Maximum callbacks dispatched before giving the host another turn.
 */
constexpr std::size_t kMaxBatch = 32;

/**
 * @brief Soft time limit per batch. An in-progress application callback may overrun it.
 */
constexpr auto kBatchBudget = std::chrono::milliseconds(4);

/**
 * @brief Maximum native timer arm interval in seconds, bounding native time conversions.
 */
constexpr CFTimeInterval kMaxTimerDelay = 24 * 60 * 60;

/**
 * @brief Positive repeat interval so the timer can be rearmed after each firing.
 */
constexpr CFTimeInterval kTimerInterval = 30 * kMaxTimerDelay;

}  // namespace

/**
 * @brief Owns the native wake source, delayed timer and queue of one host adapter.
 */
struct AppleRunLoop::Impl {
    /**
     * @brief Bind native callbacks to the owning thread's current run loop.
     * @param capacity Positive maximum number of queued tasks.
     * @throws std::invalid_argument If the capacity is zero.
     * @throws std::bad_alloc If native callback resources cannot be created.
     */
    explicit Impl(std::size_t capacity);

    /**
     * @brief Invalidate the native callback entry points before releasing them.
     */
    ~Impl();

    /**
     * @brief Signal the source and interrupt native waiting from a producer thread.
     */
    void Wake() const noexcept;

    /**
     * @brief Run a bounded batch without allowing exceptions across the C callback boundary.
     */
    void Dispatch() noexcept;

    /**
     * @brief Reschedule delayed work or request another native pass for ready work.
     */
    void ScheduleNext() noexcept;

    /**
     * @brief Remove the reusable timer from native modes when no delayed wake is needed.
     */
    void DisarmTimer() noexcept;

    /**
     * @brief Receive a signal on the owning thread.
     * @param context Borrowed adapter state registered with the native source.
     */
    static void OnSource(void* context) noexcept;

    /**
     * @brief Process a delayed deadline and reset the current native timer target.
     * @param timer Native timer that fired.
     * @param context Borrowed adapter state registered with the timer.
     */
    static void OnTimer(CFRunLoopTimerRef timer, void* context) noexcept;

    /**
     * @brief Bounded, thread-safe queue shared by the host and producers.
     */
    TaskQueue queue_;

    /**
     * @brief The only thread allowed to modify native timer registration.
     */
    const std::uint64_t owning_thread_;

    // The adapter keeps one owned reference to the host loop, the registered source and its timer.

    /**
     * @brief Retained Core Foundation loop captured on the owner thread.
     */
    CFRunLoopRef loop_;

    /**
     * @brief Owned run loop source that delivers task queue wakeups.
     */
    CFRunLoopSourceRef source_ = nullptr;

    /**
     * @brief Owned Core Foundation timer used for delayed work.
     */
    CFRunLoopTimerRef timer_ = nullptr;

    // These fields are accessed on the owner only and track timer registration and callback
    // nesting.

    /**
     * @brief Monotonic deadline currently reflected by the native timer.
     */
    std::optional<Deadline::TimePoint> armed_deadline_;

    /**
     * @brief Whether the timer is registered in the host loop's common modes.
     */
    bool timer_added_ = false;

    /**
     * @brief Guards owner-thread dispatch against nested runs.
     */
    bool dispatching_ = false;
};

/**
 * @brief Allocate native resources before exposing an adapter to producers.
 * @param capacity Maximum number of pending tasks.
 * @throws std::invalid_argument If the capacity is zero.
 * @throws std::bad_alloc If a native resource cannot be created.
 */
AppleRunLoop::Impl::Impl(std::size_t capacity)
    : queue_(capacity), owning_thread_(Detail::CurrentThreadToken()), loop_(CFRunLoopGetCurrent()) {
    CFRunLoopSourceContext sourceContext{};
    sourceContext.info    = this;
    sourceContext.perform = OnSource;
    source_               = CFRunLoopSourceCreate(nullptr, 0, &sourceContext);
    if (!source_) {
        throw std::bad_alloc();
    }
    ScopeExit releaseOnFailure([this]() noexcept { CFRelease(source_); });

#if TARGET_OS_OSX
    timer_ = Detail::CreateMacRunLoopTimer(kTimerInterval, OnTimer, this);
#else
    CFRunLoopTimerContext timerContext{};
    timerContext.info = this;
    timer_            = CFRunLoopTimerCreate(
        nullptr,
        CFAbsoluteTimeGetCurrent() + kTimerInterval,
        kTimerInterval,
        0,
        0,
        OnTimer,
        &timerContext);
#endif
    if (!timer_) {
        throw std::bad_alloc();
    }

    // Register only after construction has acquired all resources required by the callbacks.
    CFRetain(loop_);
    CFRunLoopAddSource(loop_, source_, kCFRunLoopCommonModes);
    releaseOnFailure.Release();
}

/**
 * @brief Close portable work, then invalidate both callback registrations on the owner.
 */
AppleRunLoop::Impl::~Impl() {
    CHECK(Detail::CurrentThreadToken() == owning_thread_);
    CHECK(!dispatching_);
    CFRunLoopSourceInvalidate(source_);
    CFRunLoopTimerInvalidate(timer_);
    CFRelease(source_);
    CFRelease(timer_);
    CFRelease(loop_);
}

/**
 * @brief Signal a version-zero source and wake the host run loop.
 */
void AppleRunLoop::Impl::Wake() const noexcept {
    CFRunLoopSourceSignal(source_);
    CFRunLoopWakeUp(loop_);
}

/**
 * @brief Remove an idle timer without invalidating it so it can be reused later.
 */
void AppleRunLoop::Impl::DisarmTimer() noexcept {
    if (timer_added_) {
        CFRunLoopRemoveTimer(loop_, timer_, kCFRunLoopCommonModes);
        timer_added_ = false;
    }
    armed_deadline_.reset();
}

/**
 * @brief Arm the host timer from a steady-clock delta, or signal another ready batch.
 */
void AppleRunLoop::Impl::ScheduleNext() noexcept {
    const auto due = queue_.NextDeadline();
    if (!due || *due == Deadline::TimePoint::max()) {
        DisarmTimer();
        return;
    }
    const auto remaining = Deadline(*due).Remaining();
    if (remaining <= Deadline::Duration::zero()) {
        DisarmTimer();
        Wake();
        return;
    }
    if (armed_deadline_ == due) {
        return;
    }

    // The CF timer accepts a native absolute date. Compute it from the remaining monotonic
    // interval and recheck the task's real deadline before dispatching a callback.
    const auto delay = std::chrono::duration<double>(remaining).count();
    CFRunLoopTimerSetNextFireDate(
        timer_, CFAbsoluteTimeGetCurrent() + std::min(delay, kMaxTimerDelay));
    armed_deadline_ = due;
    if (!timer_added_) {
        CFRunLoopAddTimer(loop_, timer_, kCFRunLoopCommonModes);
        timer_added_ = true;
    }
}

/**
 * @brief Claim ready callbacks without holding the queue lock or entering nested dispatch.
 */
void AppleRunLoop::Impl::Dispatch() noexcept {
    if (dispatching_) {
        // The outer callback will rearm after it returns from the nested native loop.
        return;
    }
    dispatching_ = true;
    const ScopeExit reset([this]() noexcept { dispatching_ = false; });

    const auto budget = Deadline::After(kBatchBudget);
    for (std::size_t count = 0; count < kMaxBatch; ++count) {
        try {
            if (!queue_.TryDispatchNativeTimer()) {
                auto task = queue_.TryTake();
                if (!task) {
                    break;
                }
                std::move(task).Run();
            }
        } catch (const std::exception& error) {
            Log(LogLevel::FAILURE, error.what());
        } catch (...) {
            Log(LogLevel::FAILURE, "Unhandled exception in AppleRunLoop task");
        }
        if (budget.IsExpired()) {
            break;
        }
    }
    ScheduleNext();
}

/**
 * @brief Enter the bounded dispatcher after a producer signal.
 * @param context Borrowed state of the owning adapter.
 */
void AppleRunLoop::Impl::OnSource(void* context) noexcept {
    static_cast<Impl*>(context)->Dispatch();
}

/**
 * @brief Clear the timer target before rechecking ready and delayed work.
 * @param timer Native timer associated with this registration.
 * @param context Borrowed state of the owning adapter.
 */
void AppleRunLoop::Impl::OnTimer(CFRunLoopTimerRef timer, void* context) noexcept {
    auto& impl = *static_cast<Impl*>(context);
    DCHECK(timer == impl.timer_);
    impl.armed_deadline_.reset();
    impl.Dispatch();
}

/**
 * @brief Create a task adapter on the current native loop.
 * @param capacity Maximum number of pending callbacks.
 * @throws std::invalid_argument If the capacity is zero.
 * @throws std::bad_alloc If the adapter or native callbacks cannot be allocated.
 */
AppleRunLoop::AppleRunLoop(std::size_t capacity) : impl_(std::make_unique<Impl>(capacity)) {
    impl_->queue_.SetNativeWake(
        impl_.get(), [](void* context) noexcept { static_cast<Impl*>(context)->Wake(); });
}

/**
 * @brief Release the native host registrations and remaining callbacks.
 */
AppleRunLoop::~AppleRunLoop() {
    CHECK(IsOnOwningThread());
    CHECK(!impl_->dispatching_);

    // Release application captures while the host adapter is still valid for reentrant requests.
    impl_->queue_.CloseAndDiscard();
    impl_->queue_.SetNativeWake(nullptr, nullptr);
}

/**
 * @brief Return the same scheduling destination used by direct AppleRunLoop posts.
 * @return Weak posting handle with native wakeup and owner-thread affinity.
 */
SequencedTaskRunner AppleRunLoop::GetTaskRunner() const noexcept {
    return SequencedTaskRunner(impl_->queue_.state_, impl_->owning_thread_);
}

/**
 * @brief Queue an immediate callback and signal the host.
 * @param task Callback transferred on acceptance.
 * @return True when queued.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
bool AppleRunLoop::TryPost(Task&& task) {
    return TryPostAt(std::move(task), Deadline::Clock::now());
}

/**
 * @brief Queue delayed work and notify the host to reevaluate its deadline.
 * @param task Callback transferred on acceptance.
 * @param due First eligible execution time.
 * @return True when queued.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
bool AppleRunLoop::TryPostAt(Task&& task, Deadline::TimePoint due) {
    return impl_->queue_.TryPostAt(std::move(task), due);
}

/**
 * @brief Queue an immediate callback with an independent cancellation ticket.
 * @param task Callback transferred on acceptance.
 * @return Ticket or an empty value on rejection.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
TaskTicket AppleRunLoop::TryPostCancelable(Task&& task) {
    return TryPostCancelableAt(std::move(task), Deadline::Clock::now());
}

/**
 * @brief Queue a delayed callback and signal the host if the post succeeds.
 * @param task Callback transferred on acceptance.
 * @param due First eligible execution time.
 * @return Ticket or an empty value on rejection.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
TaskTicket AppleRunLoop::TryPostCancelableAt(Task&& task, Deadline::TimePoint due) {
    return impl_->queue_.TryPostCancelableAt(std::move(task), due);
}

/**
 * @brief Close without draining and wake the host to remove any outstanding timer.
 */
void AppleRunLoop::Quit() {
    impl_->queue_.CloseAndDiscard();
}

/**
 * @brief Close for drain and wake the host to execute currently ready work.
 */
void AppleRunLoop::QuitWhenIdle() {
    impl_->queue_.Close();
}

/**
 * @brief Compare the caller to the thread that registered native callbacks.
 * @return True on the owning thread.
 */
bool AppleRunLoop::IsOnOwningThread() const noexcept {
    return Detail::CurrentThreadToken() == impl_->owning_thread_;
}

}  // namespace XOS::Common
