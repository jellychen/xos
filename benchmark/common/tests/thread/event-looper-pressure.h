/**
 * @file event-looper-pressure.h
 * @brief Exercises concurrent task submission while a native or dedicated loop drains timers.
 */

#ifndef COMMON_TESTS_THREAD_EVENT_LOOPER_PRESSURE_H
#define COMMON_TESTS_THREAD_EVENT_LOOPER_PRESSURE_H

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/thread/event-looper.h"
#include "../../../../common/thread/waitable-event.h"
#include "../../../../common/timer/timer.h"

#include <array>
#include <chrono>
#include <thread>
#include <utility>
#include <vector>

namespace XOS::Common::Tests {

/**
 * @brief Verify exact-once delivery, cancellation and bounded-queue backpressure.
 * @param loop Live EventLooper on the calling thread.
 * @param drive Pump that runs the loop until the supplied completion predicate is true.
 */
template <class Drive>
void CheckEventLooperPressure(EventLooper& loop, Drive&& drive) {
    using namespace std::chrono_literals;
    using Task                              = SequencedTaskRunner::Task;
    constexpr std::size_t kTimers           = 32768;
    constexpr std::size_t kProducers        = 4;
    constexpr std::size_t kTasksPerProducer = 1024;
    constexpr auto        kTimeout          = 45s;
    constexpr auto        kTasks            = kProducers * kTasksPerProducer;

    auto* const timer = Timer::Current();
    CHECK(timer && EventLooper::Current() == &loop);
    const auto runner = EventLooper::CurrentTaskRunner();

    // Only the owner thread updates delivery counters and per-registration visit flags.
    std::vector<unsigned char> visits(kTimers + kTasks, 0);
    std::vector<Timer::Handle> canceled;
    canceled.reserve(kTimers / 4);
    std::size_t   completedTimers = 0;
    std::size_t   completedTasks  = 0;
    WaitableEvent completed(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent saturated(WaitableEvent::ResetMode::MANUAL);
    const auto    done = [&] {
        return completedTimers == kTimers - canceled.size() && completedTasks == kTasks;
    };
    const auto checkFinished = [&] {
        if (done()) {
            completed.Signal();
            loop.Quit();
        }
    };

    // Register the entire batch before pumping so the timer capacity is actually exercised.
    for (std::size_t i = 0; i < kTimers; ++i) {
        const auto handle = timer->SetTimeout(
            [&, i] {
                CHECK(EventLooper::Current() == &loop && visits[i]++ == 0 && i % 4 != 0);
                ++completedTimers;
                checkFinished();
            },
            32 + static_cast<std::int64_t>(i % 16));
        CHECK(handle);
        if (i % 4 == 0) {
            canceled.push_back(handle);
        }
    }
    CHECK(timer->Size() == kTimers);
    for (const auto handle : canceled) {
        CHECK(timer->Cancel(handle));
    }
    CHECK(timer->Size() == kTimers - canceled.size());

    // Fill the bounded task queue before driving it. Rejected posts must retain the callable.
    const auto                          deadline = Deadline::After(kTimeout);
    std::array<std::thread, kProducers> producers;
    for (std::size_t producer = 0; producer < kProducers; ++producer) {
        producers[producer] = std::thread([&, producer] {
            CHECK(!runner.RunsTasksInCurrentSequence());
            for (std::size_t i = 0; i < kTasksPerProducer; ++i) {
                const auto index = kTimers + producer * kTasksPerProducer + i;
                Task       task([&, index] {
                    CHECK(EventLooper::Current() == &loop && visits[index]++ == 0);
                    ++completedTasks;
                    checkFinished();
                      });
                while (!runner.TryPost(std::move(task))) {
                    CHECK(task && !deadline.IsExpired());
                    saturated.Signal();
                    std::this_thread::sleep_for(100us);
                }
            }
            CHECK(completed.WaitUntil(deadline));
        });
    }
    CHECK(saturated.WaitUntil(deadline));
    std::forward<Drive>(drive)(done);
    for (auto& producer : producers) {
        producer.join();
    }
    CHECK(done() && timer->Size() == 0);
    for (std::size_t i = 0; i < visits.size(); ++i) {
        CHECK(visits[i] == (i < kTimers && i % 4 == 0 ? 0 : 1));
    }
}

}  // namespace XOS::Common::Tests

#endif  // COMMON_TESTS_THREAD_EVENT_LOOPER_PRESSURE_H
