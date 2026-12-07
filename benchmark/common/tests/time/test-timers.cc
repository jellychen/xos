/**
 * @file test-timers.cc
 * @brief Exercises timer scheduling and lifetimes using virtual monotonic time.
 */

#include "../../../../common/time/one-shot-timer.h"
#include "../../../../common/time/repeating-timer.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/thread/task-environment.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;
using TimePoint = Deadline::TimePoint;
using Task      = RunLoop::Task;

/**
 * @brief Assert a virtual time operation completed the expected number of invocations.
 * @param result Result of advancing or draining the queue.
 * @param count Expected number of callbacks.
 */
void CheckCount(const Result<std::size_t, std::errc>& result, std::size_t count) {
    CHECK(result && result.GetValue() == count);
}

/**
 * @brief Replace and reset one pending node even when it holds the last queue slot.
 */
void CheckOneShotRestart() {
    TaskEnvironment          environment(1);
    auto&                    loop = environment.GetRunLoop();
    OneShotTimer             timer(loop);
    int                      calls    = 0;
    auto                     capture  = std::make_shared<int>(7);
    const std::weak_ptr<int> retained = capture;
    CHECK(timer.Start(10ms, Task([held = std::move(capture)] {
                              static_cast<void>(held);
                              CHECK(false);
                          })));
    CheckCount(environment.FastForwardBy(5ms), 0);
    CHECK(timer.Reset() && environment.NextTaskTime() == TimePoint{15ms});

    OneShotTimer peer(loop);
    Task         rejected([] { CHECK(false); });
    const auto   full = peer.Start(1ms, std::move(rejected));
    CHECK(!full && full.GetError() == std::errc::no_buffer_space && rejected);
    const auto invalid = timer.Start(1ms, Task{});
    CHECK(!invalid && invalid.GetError() == std::errc::invalid_argument);
    CHECK(timer.IsRunning() && !retained.expired());

    CHECK(timer.Start(2ms, Task([&] {
                              CHECK(!timer.IsRunning() && loop.NowTicks() == TimePoint{7ms});
                              ++calls;
                              CHECK(timer.Start(0ms, Task([&] { ++calls; })));
                          })));
    CHECK(retained.expired() && environment.NextTaskTime() == TimePoint{7ms});
    CheckCount(environment.FastForwardUntilNoTasksRemain(), 2);
    CHECK(calls == 2 && !timer.IsRunning() && environment.NowTicks() == TimePoint{7ms});
    const auto completed = timer.Reset();
    CHECK(!completed && completed.GetError() == std::errc::operation_canceled);
}

/**
 * @brief Publish a replacement before releasing captures that can stop it reentrantly.
 */
void CheckReentrantReplacement() {
    TaskEnvironment environment(1);
    OneShotTimer    timer(environment.GetRunLoop());
    bool            called    = false;
    auto            onReplace = std::shared_ptr<void>(nullptr, [&](void*) noexcept {
        CHECK(timer.IsRunning());
        timer.Stop();
        called = true;
    });
    CHECK(timer.Start(1ms, Task([held = std::move(onReplace)] {
                              static_cast<void>(held);
                              CHECK(false);
                          })));
    CHECK(timer.Start(2ms, Task([] { CHECK(false); })));
    CHECK(called && !timer.IsRunning() && !environment.NextTaskTime());
}

/**
 * @brief Confirm that overdue ticks do not accumulate and that callbacks can change the period.
 */
void CheckRepeatingCadence() {
    TaskEnvironment                environment(1);
    RepeatingTimer                 timer(environment.GetRunLoop());
    std::array<TimePoint, 3>       times{};
    std::size_t                    count = 0;
    const RepeatingTimer::Callback replacement([&] {
        times.at(count++) = environment.NowTicks();
        timer.Stop();
    });
    const RepeatingTimer::Callback callback([&, calls = std::make_unique<int>(0)] {
        CHECK(timer.IsRunning());
        times.at(count++) = environment.NowTicks();
        if (++*calls == 1) {
            CHECK(timer.Reset());
        } else {
            CHECK(timer.Start(20ms, replacement));
        }
    });

    const auto invalid = timer.Start(0ms, callback);
    CHECK(!invalid && invalid.GetError() == std::errc::invalid_argument);
    CHECK(timer.Start(10ms, callback));
    CHECK(environment.AdvanceClock(35ms));
    CheckCount(environment.RunUntilIdle(), 1);
    CHECK(environment.NextTaskTime() == TimePoint{45ms});
    CheckCount(environment.FastForwardUntilNoTasksRemain(), 2);
    CHECK((times == std::array{TimePoint{35ms}, TimePoint{45ms}, TimePoint{65ms}}));
    CHECK(!timer.IsRunning() && timer.LastScheduleError() == std::errc{});
}

/**
 * @brief Rearm through a throwing callback and cancel the successor when a callback deletes its
 *        timer.
 */
void CheckRepeatingSelfDestruction() {
    TaskEnvironment environment(1);
    auto            timer = std::make_unique<RepeatingTimer>(environment.GetRunLoop());
    const RepeatingTimer::Callback callback([&, invocation = 0]() mutable {
        if (++invocation == 1) {
            throw std::runtime_error("test timer callback");
        }
        timer.reset();
    });
    CHECK(timer->Start(10ms, callback));
    try {
        static_cast<void>(environment.FastForwardUntilNoTasksRemain());
        CHECK(false);
    } catch (const std::runtime_error&) {
        CHECK(timer->IsRunning() && environment.NextTaskTime() == TimePoint{20ms});
    }
    CheckCount(environment.FastForwardUntilNoTasksRemain(), 1);
    CHECK(!timer && !environment.NextTaskTime());
}

/**
 * @brief Stop at the last representable tick while still delivering that invocation.
 */
void CheckRepeatingSaturation() {
    TaskEnvironment environment(1, TimePoint::max() - 5ms);
    RepeatingTimer  timer(environment.GetRunLoop());
    int             calls = 0;
    CHECK(timer.Start(3ms, RepeatingTimer::Callback([&] { ++calls; })));
    CheckCount(environment.FastForwardUntilNoTasksRemain(), 2);
    CHECK(calls == 2 && environment.NowTicks() == TimePoint::max());
    CHECK(!timer.IsRunning() && timer.LastScheduleError() == std::errc::value_too_large);
}

/**
 * @brief Deliver the ready occurrence during a soft quit while rejecting its successor.
 */
void CheckRepeatingDuringSoftQuit() {
    TaskEnvironment environment(1);
    auto&           loop = environment.GetRunLoop();
    RepeatingTimer  timer(loop);
    bool            ran = false;
    CHECK(timer.Start(1ms, RepeatingTimer::Callback([&] {
                              CHECK(!timer.IsRunning());
                              CHECK(timer.LastScheduleError() == std::errc::operation_canceled);
                              ran = true;
                          })));
    CHECK(environment.AdvanceClock(1ms));
    loop.QuitWhenIdle();
    CheckCount(environment.RunUntilIdle(), 1);
    CHECK(ran && !environment.NextTaskTime());
}

/**
 * @brief Release timer captures with the loop and safely query timers that outlive it.
 */
void CheckTimersOutliveLoop() {
    std::unique_ptr<OneShotTimer>   oneShot;
    std::unique_ptr<RepeatingTimer> repeating;
    std::weak_ptr<int>              oneShotCapture;
    std::weak_ptr<int>              repeatingCapture;
    {
        TaskEnvironment environment(2);
        oneShot          = std::make_unique<OneShotTimer>(environment.GetRunLoop());
        repeating        = std::make_unique<RepeatingTimer>(environment.GetRunLoop());
        auto single      = std::make_shared<int>(1);
        oneShotCapture   = single;
        auto periodic    = std::make_shared<int>(2);
        repeatingCapture = periodic;
        CHECK(oneShot->Start(10ms, Task([held = std::move(single)] {
                                     static_cast<void>(held);
                                     CHECK(false);
                                 })));
        CHECK(repeating->Start(10ms, RepeatingTimer::Callback([held = std::move(periodic)] {
                                       static_cast<void>(held);
                                       CHECK(false);
                                   })));
        CHECK(oneShot->IsRunning() && repeating->IsRunning());
    }
    CHECK(!oneShot->IsRunning() && !repeating->IsRunning());
    CHECK(oneShotCapture.expired() && repeatingCapture.expired());
    Task       rejected([] { CHECK(false); });
    const auto closed = oneShot->Start(10ms, std::move(rejected));
    CHECK(!closed && closed.GetError() == std::errc::operation_canceled && rejected);
    const auto reset = repeating->Reset();
    CHECK(!reset && reset.GetError() == std::errc::operation_canceled);
    oneShot->Stop();
    repeating->Stop();
}

}  // namespace

/**
 * @brief Run one-shot and repeating timer regressions.
 */
void TestTimers() {
    CheckOneShotRestart();
    CheckReentrantReplacement();
    CheckRepeatingCadence();
    CheckRepeatingSelfDestruction();
    CheckRepeatingSaturation();
    CheckRepeatingDuringSoftQuit();
    CheckTimersOutliveLoop();
}

}  // namespace XOS::Common::Tests
