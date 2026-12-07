/**
 * @file test-scoped-blocking-call.cc
 * @brief Exercises bounded worker compensation, thresholds and shutdown.
 */

#include "../../../../common/thread/scoped-blocking-call.h"
#include "../../../../common/thread/task-runner.h"
#include "../../../../common/thread/waitable-event.h"
#include "../../../../common/diagnostics/check.h"

#include <chrono>
#include <memory>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;
using ResetMode = WaitableEvent::ResetMode;
using Task      = TaskRunner::Task;

/**
 * @brief Keep a second sequence runnable and restore one-slot concurrency after blocking ends.
 */
void CheckCompensationAndRecovery() {
    WaitableEvent blocked(ResetMode::MANUAL);
    WaitableEvent release(ResetMode::MANUAL);
    WaitableEvent peerRan(ResetMode::MANUAL);
    WaitableEvent sequenceDone(ResetMode::MANUAL);
    WaitableEvent normalRunning(ResetMode::MANUAL);
    WaitableEvent releaseNormal(ResetMode::MANUAL);
    WaitableEvent waitingRan(ResetMode::MANUAL);
    TaskRunner pool(TaskRunnerOptions{.workers_ = 1, .capacity_ = 4, .compensation_workers_ = 1});
    const auto sequence = pool.CreateSequencedTaskRunner();
    CHECK(sequence.TryPost(Task([&] {
        const ScopedBlockingCall blocking(BlockingType::WILL_BLOCK);
        CHECK(sequence.RunsTasksInCurrentSequence());
        blocked.Signal();
        CHECK(release.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(blocked.WaitUntil(Deadline::After(5s)));
    CHECK(sequence.TryPost(Task([&] { sequenceDone.Signal(); })));
    CHECK(pool.TryPost(Task([&] {
        CHECK(!sequence.RunsTasksInCurrentSequence());
        peerRan.Signal();
    })));
    CHECK(peerRan.WaitUntil(Deadline::After(5s)));
    CHECK(!sequenceDone.WaitUntil(Deadline::After(0ms)));
    release.Signal();
    CHECK(sequenceDone.WaitUntil(Deadline::After(5s)));

    CHECK(pool.TryPost(Task([&] {
        normalRunning.Signal();
        CHECK(releaseNormal.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(normalRunning.WaitUntil(Deadline::After(5s)));
    CHECK(pool.TryPost(Task([&] { waitingRan.Signal(); })));
    CHECK(!waitingRan.WaitUntil(Deadline::After(20ms)));
    releaseNormal.Signal();
    CHECK(waitingRan.WaitUntil(Deadline::After(5s)));
}

/**
 * @brief Keep the legacy single-worker behavior when compensation is disabled.
 */
void CheckDisabledCompensation() {
    WaitableEvent blocked(ResetMode::MANUAL);
    WaitableEvent release(ResetMode::MANUAL);
    WaitableEvent peerRan(ResetMode::MANUAL);
    TaskRunner    pool(1, 2);
    CHECK(pool.TryPost(Task([&] {
        const ScopedBlockingCall blocking(BlockingType::WILL_BLOCK);
        blocked.Signal();
        CHECK(release.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(blocked.WaitUntil(Deadline::After(5s)));
    CHECK(pool.TryPost(Task([&] { peerRan.Signal(); })));
    CHECK(!peerRan.WaitUntil(Deadline::After(20ms)));
    release.Signal();
    CHECK(peerRan.WaitUntil(Deadline::After(5s)));
}

/**
 * @brief Activate a MAY_BLOCK slot only after its configured steady-clock threshold.
 */
void CheckMayBlockThreshold() {
    constexpr auto      kThreshold = 60ms;
    WaitableEvent       started(ResetMode::MANUAL);
    WaitableEvent       release(ResetMode::MANUAL);
    WaitableEvent       ran(ResetMode::MANUAL);
    Deadline::TimePoint begin;
    TaskRunner          pool(TaskRunnerOptions{
                 .workers_              = 1,
                 .capacity_             = 2,
                 .compensation_workers_ = 1,
                 .may_block_threshold_  = kThreshold});
    CHECK(pool.TryPost(Task([&] {
        begin = Deadline::Clock::now();
        const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
        started.Signal();
        CHECK(release.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(started.WaitUntil(Deadline::After(5s)));
    CHECK(pool.TryPost(Task([&] {
        CHECK(Deadline::Clock::now() >= begin + kThreshold);
        ran.Signal();
    })));
    CHECK(ran.WaitUntil(Deadline::After(5s)));
    release.Signal();
}

/**
 * @brief Upgrade a MAY_BLOCK scope once and keep compensation until its outer scope ends.
 */
void CheckNestedEscalation() {
    WaitableEvent started(ResetMode::MANUAL);
    WaitableEvent escalate(ResetMode::MANUAL);
    WaitableEvent upgraded(ResetMode::MANUAL);
    WaitableEvent release(ResetMode::MANUAL);
    WaitableEvent firstRan(ResetMode::MANUAL);
    WaitableEvent secondRan(ResetMode::MANUAL);
    TaskRunner    pool(TaskRunnerOptions{
           .workers_ = 1, .capacity_ = 3, .compensation_workers_ = 1, .may_block_threshold_ = 1h});
    CHECK(pool.TryPost(Task([&] {
        const ScopedBlockingCall outer(BlockingType::MAY_BLOCK);
        started.Signal();
        CHECK(escalate.WaitUntil(Deadline::After(5s)));
        {
            const ScopedBlockingCall inner(BlockingType::WILL_BLOCK);
        }
        upgraded.Signal();
        CHECK(release.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(started.WaitUntil(Deadline::After(5s)));
    CHECK(pool.TryPost(Task([&] { firstRan.Signal(); })));
    CHECK(!firstRan.WaitUntil(Deadline::After(20ms)));
    escalate.Signal();
    CHECK(upgraded.WaitUntil(Deadline::After(5s)));
    CHECK(firstRan.WaitUntil(Deadline::After(5s)));
    CHECK(pool.TryPost(Task([&] { secondRan.Signal(); })));
    CHECK(secondRan.WaitUntil(Deadline::After(5s)));
    release.Signal();
}

/**
 * @brief Limit blocked-group compensation independently of ordinary workers.
 */
void CheckSeparateGroupLimit() {
    constexpr TaskTraits kBlocking{.may_block_ = true};
    WaitableEvent        firstStarted(ResetMode::MANUAL);
    WaitableEvent        secondStarted(ResetMode::MANUAL);
    WaitableEvent        releaseFirst(ResetMode::MANUAL);
    WaitableEvent        releaseSecond(ResetMode::MANUAL);
    WaitableEvent        pendingRan(ResetMode::MANUAL);
    WaitableEvent        ordinaryRan(ResetMode::MANUAL);
    TaskRunner           pool(TaskRunnerOptions{
                  .workers_                       = 1,
                  .capacity_                      = 2,
                  .blocking_workers_              = 1,
                  .blocking_capacity_             = 3,
                  .blocking_compensation_workers_ = 1});
    CHECK(pool.TryPost(
        Task([&] {
            const ScopedBlockingCall blocking(BlockingType::WILL_BLOCK);
            firstStarted.Signal();
            CHECK(releaseFirst.WaitUntil(Deadline::After(5s)));
        }),
        kBlocking));
    CHECK(firstStarted.WaitUntil(Deadline::After(5s)));
    CHECK(pool.TryPost(
        Task([&] {
            const ScopedBlockingCall blocking(BlockingType::WILL_BLOCK);
            secondStarted.Signal();
            CHECK(releaseSecond.WaitUntil(Deadline::After(5s)));
        }),
        kBlocking));
    CHECK(secondStarted.WaitUntil(Deadline::After(5s)));
    CHECK(pool.TryPost(Task([&] { pendingRan.Signal(); }), kBlocking));
    CHECK(pool.TryPost(Task([&] { ordinaryRan.Signal(); })));
    CHECK(ordinaryRan.WaitUntil(Deadline::After(5s)));
    CHECK(!pendingRan.WaitUntil(Deadline::After(20ms)));
    releaseSecond.Signal();
    CHECK(pendingRan.WaitUntil(Deadline::After(5s)));
    releaseFirst.Signal();
}

/**
 * @brief Allow a late annotation to start a worker while the destructor is joining.
 */
void CheckCompensationDuringClose() {
    WaitableEvent entered(ResetMode::MANUAL);
    WaitableEvent closed(ResetMode::MANUAL);
    WaitableEvent drained(ResetMode::MANUAL);
    auto          pool = std::make_unique<TaskRunner>(
        TaskRunnerOptions{.workers_ = 1, .capacity_ = 2, .compensation_workers_ = 1});
    CHECK(pool->TryPost(Task([&] {
        entered.Signal();
        CHECK(closed.WaitUntil(Deadline::After(5s)));
        const ScopedBlockingCall blocking(BlockingType::WILL_BLOCK);
        CHECK(drained.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(entered.WaitUntil(Deadline::After(5s)));
    CHECK(pool->TryPost(Task([&] { drained.Signal(); })));
    auto onClose = std::shared_ptr<void>(nullptr, [&](void*) noexcept { closed.Signal(); });
    CHECK(pool->TryPostAt(
        Task([held = std::move(onClose)] {
            static_cast<void>(held);
            CHECK(false);
        }),
        Deadline::TimePoint::max()));

    std::thread closer([owned = std::move(pool)]() mutable { owned.reset(); });
    CHECK(drained.WaitUntil(Deadline::After(5s)));
    closer.join();
}

}  // namespace

/**
 * @brief Run worker blocking compensation regressions.
 */
void TestScopedBlockingCall() {
    const ScopedBlockingCall outsidePool(BlockingType::WILL_BLOCK);
    CheckCompensationAndRecovery();
    CheckDisabledCompensation();
    CheckMayBlockThreshold();
    CheckNestedEscalation();
    CheckSeparateGroupLimit();
    CheckCompensationDuringClose();
}

}  // namespace XOS::Common::Tests
