/**
 * @file test-thread.cc
 * @brief Exercises Common's thread contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/thread/task-runner.h"
#include "../../../../common/thread/waitable-event.h"
#include "../../../../common/functional/scope-exit.h"

#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace XOS::Common::Tests {

/**
 * @brief Verify manual and automatic event reset and timed waiting.
 */
void TestEvents() {
    using TimePoint = XOS::Common::Deadline::TimePoint;
    // A stored signal is visible even when the wait has no remaining time.
    const XOS::Common::Deadline expired(TimePoint::min());
    XOS::Common::WaitableEvent  automatic(XOS::Common::WaitableEvent::ResetMode::AUTOMATIC);
    automatic.Signal();
    CHECK(automatic.WaitUntil(expired));
    CHECK(!automatic.WaitUntil(expired));

    XOS::Common::WaitableEvent manual(XOS::Common::WaitableEvent::ResetMode::MANUAL);
    std::thread           worker([&] { manual.Signal(); });
    CHECK(manual.WaitUntil(XOS::Common::Deadline::After(5s)));
    CHECK(manual.WaitUntil(expired));
    worker.join();
    manual.Reset();
    CHECK(!manual.WaitUntil(expired));
}

/**
 * @brief Exercise queue rejections, ordering, closure and pending callback destruction.
 */
void TestQueue() {
    XOS::Common::TaskQueue queue(2);
    int               executed = 0;
    const auto        due      = XOS::Common::Deadline::Clock::now();
    CHECK(queue.TryPostAt(XOS::Common::TaskQueue::Task([&] { CHECK(++executed == 1); }), due));
    CHECK(queue.TryPostAt(XOS::Common::TaskQueue::Task([&] { CHECK(++executed == 2); }), due));
    XOS::Common::TaskQueue::Task rejected([&] { CHECK(false); });
    CHECK(!queue.TryPost(std::move(rejected)) && rejected);
    queue.TryTake().Run();
    queue.WaitTake().Run();

    // Closing drops a future task, releases its captures and lets ready work finish.
    auto                     capture = std::make_shared<int>(9);
    const std::weak_ptr<int> held    = capture;
    CHECK(queue.TryPostAt(
        XOS::Common::TaskQueue::Task([keep = std::move(capture)] { CHECK(!keep); }),
        XOS::Common::Deadline::TimePoint::max()));
    CHECK(!queue.TryTake());
    CHECK(queue.TryPost(XOS::Common::TaskQueue::Task([&] { ++executed; })));
    queue.Close();
    CHECK(held.expired() && !queue.TryPost(std::move(rejected)) && rejected);
    queue.WaitTake().Run();
    CHECK(!queue.WaitTake() && executed == 3);
}

/**
 * @brief Verify the runner contains exceptions and resumes ordered dispatch.
 */
void TestRunner() {
    XOS::Common::WaitableEvent complete(XOS::Common::WaitableEvent::ResetMode::MANUAL);
    int                   step = 0;
    {
        XOS::Common::TaskRunner runner(1, 8);
        CHECK(!runner.IsRunningOnCurrentThread());
        CHECK(runner.TryPost(XOS::Common::TaskRunner::Task([&] {
            CHECK(runner.IsRunningOnCurrentThread() && ++step == 1);
            throw std::runtime_error("retained runner after task exception");
        })));
        const auto due = XOS::Common::Deadline::After(10ms).GetTimePoint();
        CHECK(runner.TryPostAt(
            XOS::Common::TaskRunner::Task([&] {
                CHECK(XOS::Common::Deadline::Clock::now() >= due && ++step == 2);
                complete.Signal();
            }),
            due));
        CHECK(complete.WaitUntil(XOS::Common::Deadline::After(5s)));
    }
    CHECK(step == 2);

    // A small queue stresses concurrent posts and ensures each task is executed exactly once.
    constexpr std::size_t                     kTasks     = 192;
    constexpr std::size_t                     kProducers = 4;
    std::array<std::atomic<unsigned>, kTasks> executions{};
    {
        XOS::Common::TaskRunner       pool(3, 7);
        std::vector<std::thread> producers;
        producers.reserve(kProducers);
        const ScopeExit joinProducers([&producers]() noexcept {
            for (auto& producer : producers) {
                producer.join();
            }
        });
        for (std::size_t producer = 0; producer < kProducers; ++producer) {
            producers.emplace_back([&, producer] {
                for (std::size_t index = producer; index < kTasks; index += kProducers) {
                    XOS::Common::TaskRunner::Task task(
                        [&, index] { executions[index].fetch_add(1, std::memory_order_relaxed); });
                    while (!pool.TryPost(std::move(task))) {
                        std::this_thread::yield();
                    }
                }
            });
        }
        // Producers are joined first. The pool then drains every accepted ready task.
    }
    for (const auto& count : executions) {
        CHECK(count.load(std::memory_order_relaxed) == 1);
    }
}

}  // namespace XOS::Common::Tests
