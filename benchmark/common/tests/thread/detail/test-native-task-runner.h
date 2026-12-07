/**
 * @file test-native-task-runner.h
 * @brief Checks posting through a native sequence handle during adapter teardown.
 */

#ifndef COMMON_THREAD_DETAIL_TEST_NATIVE_TASK_RUNNER_H
#define COMMON_THREAD_DETAIL_TEST_NATIVE_TASK_RUNNER_H

#include "../../../../../common/thread/waitable-event-watcher.h"
#include "../../../../../common/diagnostics/check.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {

/**
 * @brief Exercise posting and cancellation concurrently with destruction of the native adapter.
 * @tparam Loop Native loop adapter providing a sequenced posting destination.
 * @param loop Owner-thread adapter with capacity for at least two pending tasks.
 */
template <class Loop>
void CheckNativeTaskRunnerLifetime(std::unique_ptr<Loop> loop) {
    const auto runner = loop->GetTaskRunner();
    CHECK(runner.RunsTasksInCurrentSequence());

    // Keep a reservation pending throughout teardown while the producer exercises native wakes.
    WaitableEvent        event(WaitableEvent::ResetMode::AUTOMATIC);
    WaitableEventWatcher watcher;
    CHECK(watcher.StartWatching(
        event,
        WaitableEventWatcher::EventCallback([](WaitableEvent*) { CHECK(false); }),
        runner));

    // Synchronize after one successful native wake and let the producer race later wakes with
    // close.
    WaitableEvent     started(WaitableEvent::ResetMode::MANUAL);
    std::atomic<bool> closed{false};
    std::thread       producer([&] {
        using Task = SequencedTaskRunner::Task;
        CHECK(!runner.RunsTasksInCurrentSequence());
        const auto first = runner.TryPostCancelableAt(Task([] {}), Deadline::TimePoint::max());
        CHECK(first && first.Cancel());
        started.Signal();
        while (!closed.load()) {
            Task task([] {});
            if (const auto ticket =
                    runner.TryPostCancelableAt(std::move(task), Deadline::TimePoint::max())) {
                static_cast<void>(ticket.Cancel());
            } else {
                CHECK(task);
            }
        }

        Task rejected([] {});
        CHECK(!runner.TryPost(std::move(rejected)) && rejected);
    });
    CHECK(started.WaitUntil(Deadline::After(std::chrono::seconds(3))));
    loop.reset();
    closed.store(true);
    producer.join();
    CHECK(!runner.RunsTasksInCurrentSequence());

    // A live event retains its next automatic signal after the native destination disappears.
    event.Signal();
    CHECK(event.IsSignaled());
    watcher.StopWatching();
}

}  // namespace XOS::Common::Tests

#endif  // COMMON_THREAD_DETAIL_TEST_NATIVE_TASK_RUNNER_H
