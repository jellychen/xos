/**
 * @file test-task-thread.cc
 * @brief Verifies dedicated dispatch, thread-local timers, and shutdown ownership.
 */

#include "../../../../common/thread/task-thread.h"
#include "../../../../common/diagnostics/check.h"

#include <array>
#include <chrono>
#include <future>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Wait for a signal without letting a broken worker hang the regression suite.
 * @tparam T Result type written by the producer.
 * @param signal Future tied to the producer's progress.
 * @return The published value, if any.
 */
template <typename T>
T Await(std::future<T>& signal) {
    CHECK(signal.wait_for(5s) == std::future_status::ready);
    return signal.get();
}

/**
 * @brief Start a worker while checking that setup publishes a usable owner.
 * @return Dedicated thread owned by the current regression.
 */
std::unique_ptr<TaskThread> StartWorker() {
    auto started = TaskThread::Start(8);
    CHECK(started);
    return std::move(started).GetValue();
}

/**
 * @brief Verify that external posts, local posts and elapsed timers use the same worker.
 */
void CheckLocalDispatch() {
    auto                          worker = StartWorker();
    const auto                    caller = std::this_thread::get_id();
    std::promise<std::thread::id> completed;
    auto                          completion = completed.get_future();
    CHECK(!worker->IsCurrentThread());

    // An unhandled application exception must leave the worker available for later tasks.
    CHECK(worker->TryPost([] { throw std::runtime_error("TaskThread regression callback"); }));
    CHECK(worker->TryPost([] { throw 42; }));
    CHECK(worker->TryPost([&] {
        CHECK(worker->IsCurrentThread());
        CHECK(TaskThread::CurrentTaskRunner().RunsTasksInCurrentSequence());
        auto* timer = TaskThread::CurrentTimer();
        CHECK(timer && timer == Timer::Current());
        CHECK(timer->SetTimeout(
            [&, timer] {
                CHECK(worker->IsCurrentThread() && TaskThread::CurrentTimer() == timer);
                CHECK(TaskThread::CurrentTaskRunner().TryPost(TaskThread::Task([&, timer] {
                    const auto stopped = worker->Stop();
                    CHECK(
                        !stopped && stopped.GetError() == std::errc::resource_deadlock_would_occur);
                    CHECK(!timer->SetTimeout([] { CHECK(false); }));
                    completed.set_value(std::this_thread::get_id());
                })));
            },
            3));
    }));
    CHECK(Await(completion) != caller);
    CHECK(worker->Join() && worker->Join());
    CHECK(!worker->TryPost([] { CHECK(false); }));
}

/**
 * @brief Verify both shutdown policies while one task has already been claimed.
 * @param discardReady Whether the initial drain request is strengthened to discard.
 */
void CheckShutdown(bool discardReady) {
    auto               worker = StartWorker();
    const auto         runner = worker->GetTaskRunner();
    std::promise<void> entered;
    std::promise<void> release;
    auto               entrance = entered.get_future();
    auto               released = release.get_future();
    int                count    = 0;

    // Hold dispatch while the caller queues work on both sides of the shutdown cutoff.
    CHECK(worker->TryPost([&] {
        auto* timer = TaskThread::CurrentTimer();
        CHECK(timer && timer->SetInterval([] { CHECK(false); }, 60'000));
        entered.set_value();
        Await(released);
        CHECK(!timer->SetTimeout([] { CHECK(false); }));
    }));
    Await(entrance);
    CHECK(worker->TryPost([&] { ++count; }));
    CHECK(worker->TryPostDelayed([] { CHECK(false); }, 1h));
    worker->RequestStop();
    if (discardReady) {
        worker->RequestStop(TaskThread::StopMode::DISCARD_PENDING);
    }
    TaskThread::Task rejected([] { CHECK(false); });
    CHECK(!runner.TryPost(std::move(rejected)) && rejected);

    release.set_value();
    CHECK(worker->Join());
    CHECK(count == (discardReady ? 0 : 1));
    worker.reset();
    CHECK(!runner.TryPost(std::move(rejected)) && rejected);
}

/**
 * @brief Race several retained posting handles with close while the worker is occupied.
 * @details Accepted callbacks must drain exactly once. Rejected callbacks retain their captures.
 */
void CheckConcurrentShutdown() {
    auto               worker = StartWorker();
    auto               runner = worker->GetTaskRunner();
    std::promise<void> occupied;
    std::promise<void> release;
    std::promise<void> startRace;
    auto               entrance = occupied.get_future();
    auto               released = release.get_future();
    const auto         start    = startRace.get_future().share();

    CHECK(runner.TryPost(TaskThread::Task([&] {
        occupied.set_value();
        Await(released);
    })));
    Await(entrance);

    // The worker waits while the queue accepts or rejects each producer's unique token.
    constexpr std::size_t                    kProducers = 4;
    constexpr std::size_t                    kAttempts  = 16;
    std::array<bool, kProducers * kAttempts> accepted{};
    std::array<unsigned, accepted.size()>    executions{};
    std::array<std::thread, kProducers>      producers;
    for (std::size_t index = 0; index < producers.size(); ++index) {
        producers[index] = std::thread([&, index, runner] {
            CHECK(start.wait_for(5s) == std::future_status::ready);
            for (std::size_t post = 0; post < kAttempts; ++post) {
                const auto       slot = index * kAttempts + post;
                TaskThread::Task callback(
                    [&, token = std::make_unique<std::size_t>(slot)] { ++executions[*token]; });
                accepted[slot] = runner.TryPost(std::move(callback));
                CHECK(static_cast<bool>(callback) != accepted[slot]);
            }
        });
    }
    std::thread closer([&] {
        CHECK(start.wait_for(5s) == std::future_status::ready);
        worker->RequestStop();
    });
    startRace.set_value();
    for (auto& producer : producers) {
        producer.join();
    }
    closer.join();
    CHECK(!runner.TryPost(TaskThread::Task([] { CHECK(false); })));

    std::thread joiner([&] { CHECK(worker->Join()); });
    release.set_value();
    CHECK(worker->Join());
    joiner.join();
    for (std::size_t slot = 0; slot < accepted.size(); ++slot) {
        CHECK(executions[slot] == static_cast<unsigned>(accepted[slot]));
    }
}

/**
 * @brief Verify that a callback can release the owner without joining itself.
 */
void CheckOwnerReleaseOnWorker() {
    auto               worker = StartWorker();
    const auto         runner = worker->GetTaskRunner();
    std::promise<void> release;
    std::promise<void> completed;
    auto               released   = release.get_future();
    auto               completion = completed.get_future();

    CHECK(runner.TryPost(TaskThread::Task([&] {
        // Wait until the caller has finished posting through the separate handle.
        Await(released);
        CHECK(worker->IsCurrentThread());
        worker.reset();
        completed.set_value();
    })));
    release.set_value();
    Await(completion);
    CHECK(!worker && !runner.TryPost(TaskThread::Task([] { CHECK(false); })));
}

/**
 * @brief Verify destruction off the worker joins the claimed callback and drops delayed work.
 */
void CheckOwnerJoinOnDestruction() {
    auto               worker = StartWorker();
    const auto         runner = worker->GetTaskRunner();
    std::promise<void> occupied;
    std::promise<void> release;
    auto               entrance = occupied.get_future();
    auto               released = release.get_future();
    bool               finished = false;
    CHECK(worker->TryPost([&] {
        occupied.set_value();
        Await(released);
        finished = true;
    }));
    Await(entrance);
    CHECK(worker->TryPostDelayed([] { CHECK(false); }, 1h));
    release.set_value();
    worker.reset();
    CHECK(finished && !runner.TryPost(TaskThread::Task([] { CHECK(false); })));
}

}  // namespace

/**
 * @brief Run dedicated-thread startup, dispatch, and shutdown regressions.
 */
void TestTaskThread() {
    const auto rejected = TaskThread::Start(0);
    CHECK(!rejected && rejected.GetError() == std::errc::invalid_argument);
    CheckLocalDispatch();
    CheckShutdown(false);
    CheckShutdown(true);
    CheckConcurrentShutdown();
    CheckOwnerReleaseOnWorker();
    CheckOwnerJoinOnDestruction();
}

}  // namespace XOS::Common::Tests
