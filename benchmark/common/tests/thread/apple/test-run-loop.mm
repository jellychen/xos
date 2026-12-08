/**
 * @file test-run-loop.mm
 * @brief Validates native wakeups, delayed tasks and bounded dispatch on the Apple run loop.
 */

#include "../../../../../common/thread/backend/apple/run-loop.h"
#include "../../../../../common/thread/event-looper.h"
#include "../../../../../common/time/one-shot-timer.h"
#include "../../../../../common/timer/timer.h"
#include "../detail/test-native-task-runner.h"
#include "../../../../../common/thread/post-task-and-reply.h"
#include "../../../../../common/diagnostics/check.h"
#include "../../../../../common/functional/scope-exit.h"

#include <algorithm>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>

#import <CoreFoundation/CoreFoundation.h>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Drive the default native mode until an expected state is reached.
 * @tparam Predicate Callable that reports whether the state has been reached.
 * @param complete Predicate checked on the owner thread.
 * @return True before the test timeout.
 */
template <class Predicate>
bool PumpUntil(Predicate complete) {
    const auto limit = Deadline::After(3s);
    while (!complete()) {
        const auto remaining = std::chrono::duration<double>(limit.Remaining()).count();
        if (remaining <= 0) {
            return false;
        }
        // A timer can change the predicate without making CFRunLoop return for a handled source.
        const auto status =
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, std::min(remaining, 0.02), true);
        if (status == kCFRunLoopRunFinished) {
            return complete();
        }
    }
    return true;
}

/**
 * @brief Verify that an earlier cross-thread post replaces an armed native timer.
 */
void CheckNativeScheduling() {
    AppleRunLoop loop(8);
    const auto   runner = loop.GetTaskRunner();
    const auto   owner  = std::this_thread::get_id();
    const auto   later  = loop.TryPostCancelableAt(
        AppleRunLoop::Task([] { CHECK(false); }), Deadline::After(30s).GetTimePoint());
    CHECK(later.IsPending());
    const auto discarded = loop.TryPostCancelable(AppleRunLoop::Task([] { CHECK(false); }));
    CHECK(discarded.IsPending() && discarded.Cancel() && !discarded.IsPending());

    // Process the first source signal so the native timer initially points at the later task.
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.1, true);
    int         completed = 0;
    std::thread producer([&] {
        CHECK(!loop.IsOnOwningThread() && !runner.RunsTasksInCurrentSequence());
        const auto due = Deadline::After(10ms).GetTimePoint();
        CHECK(
            loop.TryPost(AppleRunLoop::Task([] { throw std::runtime_error("native callback"); })));
        CHECK(runner.TryPostAt(
            AppleRunLoop::Task([&, due] {
                CHECK(loop.IsOnOwningThread() && std::this_thread::get_id() == owner);
                CHECK(Deadline::Clock::now() >= due);
                ++completed;
            }),
            due));
    });
    CHECK(PumpUntil([&] { return completed == 1; }));
    producer.join();
    CHECK(later.Cancel() && !later.IsPending());
}

/**
 * @brief Wait on a producer until the owner is actually sleeping in the native loop.
 * @param host Live native loop whose owner will enter the default mode.
 */
void WaitForNativeSleep(CFRunLoopRef host) {
    const auto limit = Deadline::After(3s);
    while (!CFRunLoopIsWaiting(host)) {
        CHECK(!limit.IsExpired());
        std::this_thread::yield();
    }
}

/**
 * @brief Wake an idle native UI loop when a pending watch receives its signal.
 */
void CheckNativeWaitableEvent() {
    AppleRunLoop         loop(1);
    const auto           runner = loop.GetTaskRunner();
    const auto           host   = CFRunLoopGetCurrent();
    WaitableEvent        event(WaitableEvent::ResetMode::AUTOMATIC);
    WaitableEventWatcher watcher;
    bool                 delivered = false;
    CHECK(watcher.StartWatching(
        event,
        WaitableEventWatcher::EventCallback([&](WaitableEvent* source) {
            CHECK(source == &event && runner.RunsTasksInCurrentSequence());
            delivered = true;
            CFRunLoopStop(host);
        }),
        runner));

    std::thread producer([&] {
        WaitForNativeSleep(host);
        event.Signal();
    });
    const auto  status = CFRunLoopRunInMode(kCFRunLoopDefaultMode, 4, false);
    producer.join();
    CHECK(status == kCFRunLoopRunStopped && delivered && !event.IsSignaled());
}

/**
 * @brief Wake the native loop to deliver a move-only worker result on the owner thread.
 */
void CheckNativeTaskReply() {
    AppleRunLoop loop(1);
    TaskRunner   worker(1, 1);
    const auto   runner   = loop.GetTaskRunner();
    const auto   host     = CFRunLoopGetCurrent();
    int          received = 0;
    CHECK(PostTaskAndReplyWithResult(
        worker,
        runner,
        OnceCallback<std::unique_ptr<int>()>([host] {
            WaitForNativeSleep(host);
            return std::make_unique<int>(27);
        }),
        OnceCallback<void(std::unique_ptr<int>)>([&](std::unique_ptr<int> value) {
            CHECK(runner.RunsTasksInCurrentSequence());
            received = *value;
            CFRunLoopStop(host);
        })));
    CHECK(CFRunLoopRunInMode(kCFRunLoopDefaultMode, 4, false) == kCFRunLoopRunStopped);
    CHECK(received == 27);
}

/**
 * @brief Verify a busy queue yields to native events and drains after a soft quit.
 */
void CheckBoundedDispatch() {
    constexpr int kTasks = 128;
    AppleRunLoop  loop(kTasks + 1);
    int           executed = 0;
    for (int index = 0; index < kTasks; ++index) {
        CHECK(loop.TryPost(AppleRunLoop::Task([&] { ++executed; })));
    }

    // One handled source is enough to start work while leaving subsequent turns available.
    CHECK(PumpUntil([&] { return executed != 0; }));
    CHECK(executed < kTasks);
    loop.QuitWhenIdle();
    AppleRunLoop::Task rejected([] { CHECK(false); });
    CHECK(!loop.TryPost(std::move(rejected)) && rejected);
    CHECK(PumpUntil([&] { return executed == kTasks; }));
}

/**
 * @brief Verify nested host pumping continues to handle native timers without reentering tasks.
 */
void CheckNestedLoop() {
    AppleRunLoop loop(2);
    bool         nestedTimerFired = false;
    int          executed         = 0;
    CHECK(loop.TryPost(AppleRunLoop::Task([&] {
        CHECK(++executed == 1);
        CHECK(loop.TryPost(AppleRunLoop::Task([&] { ++executed; })));

        // This native timer must fire inside the nested host loop while the posted task waits.
        CFRunLoopTimerContext context{};
        context.info     = &nestedTimerFired;
        const auto timer = CFRunLoopTimerCreate(
            nullptr,
            CFAbsoluteTimeGetCurrent() + 0.005,
            0,
            0,
            0,
            [](CFRunLoopTimerRef, void* data) { *static_cast<bool*>(data) = true; },
            &context);
        CHECK(timer != nullptr);
        const ScopeExit dispose([timer]() noexcept {
            CFRunLoopTimerInvalidate(timer);
            CFRelease(timer);
        });
        CFRunLoopAddTimer(CFRunLoopGetCurrent(), timer, kCFRunLoopDefaultMode);
        CHECK(PumpUntil([&] { return nestedTimerFired; }));
        CHECK(executed == 1);
    })));
    CHECK(PumpUntil([&] { return executed == 2; }));
    CHECK(nestedTimerFired);
}

/**
 * @brief Verify hosted timers dispatch and that stopping Common leaves the host running.
 */
void CheckEventLooperHostTimer() {
    auto created = EventLooper::Create(EventLooper::Mode::HOST, 1);
    CHECK(created);
    auto&      loop   = *created.GetValue();
    const auto runner = EventLooper::CurrentTaskRunner();
    CHECK(runner.TryPostAt(
        OnceCallback<void()>([] { CHECK(false); }), Deadline::After(3s).GetTimePoint()));
    bool timerFired = false;
    CHECK(Timer::Current()->SetTimeout(
        [&] {
            CHECK(EventLooper::Current() == &loop && runner.RunsTasksInCurrentSequence());
            timerFired = true;
            loop.Quit();
        },
        5));
    CHECK(PumpUntil([&] { return timerFired; }));
    CHECK(!loop.GetTaskRunner().TryPost(OnceCallback<void()>([] { CHECK(false); })));

    bool                  hostFired = false;
    CFRunLoopTimerContext context{};
    context.info     = &hostFired;
    const auto timer = CFRunLoopTimerCreate(
        nullptr,
        CFAbsoluteTimeGetCurrent(),
        0,
        0,
        0,
        [](CFRunLoopTimerRef, void* data) { *static_cast<bool*>(data) = true; },
        &context);
    CHECK(timer);
    const ScopeExit dispose([timer]() noexcept {
        CFRunLoopTimerInvalidate(timer);
        CFRelease(timer);
    });
    CFRunLoopAddTimer(CFRunLoopGetCurrent(), timer, kCFRunLoopDefaultMode);
    CHECK(PumpUntil([&] { return hostFired; }));
}

/**
 * @brief Verify shutdown reaches the owned pump after a nested native activation returns.
 */
void CheckEventLooperNestedStop() {
    std::thread owner([] {
        auto created = EventLooper::Create();
        CHECK(created);
        auto&         loop = *created.GetValue();
        OneShotTimer  taskTimer(loop);
        WaitableEvent nested(WaitableEvent::ResetMode::MANUAL);
        std::thread   producer([&] {
            CHECK(nested.WaitUntil(Deadline::After(3s)));
            loop.Quit();
        });
        CHECK(taskTimer.Start(1ms, OnceCallback<void()>([&] {
                                  nested.Signal();
                                  CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1, true);
                              })));

        // A native watchdog still fires if Quit clears the Common queue but loses its wake.
        bool                  timedOut = false;
        CFRunLoopTimerContext context{};
        context.info        = &timedOut;
        const auto watchdog = CFRunLoopTimerCreate(
            nullptr,
            CFAbsoluteTimeGetCurrent() + 3,
            0,
            0,
            0,
            [](CFRunLoopTimerRef, void* data) {
                *static_cast<bool*>(data) = true;
                CFRunLoopStop(CFRunLoopGetCurrent());
            },
            &context);
        CHECK(watchdog);
        const ScopeExit dispose([watchdog]() noexcept {
            CFRunLoopTimerInvalidate(watchdog);
            CFRelease(watchdog);
        });
        CFRunLoopAddTimer(CFRunLoopGetCurrent(), watchdog, kCFRunLoopDefaultMode);
        const auto exit = loop.Run();
        producer.join();
        CHECK(exit && exit.GetValue() == 0 && !timedOut);
    });
    owner.join();
}

}  // namespace

/**
 * @brief Run Apple host message pump tests through the actual native run loop.
 */
void TestAppleRunLoop() {
    CheckNativeScheduling();
    CheckNativeWaitableEvent();
    CheckNativeTaskReply();
    CheckNativeTaskRunnerLifetime(std::make_unique<AppleRunLoop>(2));
    CheckBoundedDispatch();
    CheckNestedLoop();
    CheckEventLooperHostTimer();
    CheckEventLooperNestedStop();
}

}  // namespace XOS::Common::Tests
