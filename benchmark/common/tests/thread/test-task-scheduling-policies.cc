/**
 * @file test-task-scheduling-policies.cc
 * @brief Exercises priority rounds, blocking isolation, and coordinated shutdown.
 */

#include "../../../../common/thread/task-runner.h"
#include "../../../../common/thread/waitable-event.h"
#include "../../../../common/diagnostics/check.h"

#include <chrono>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;
using Task = TaskRunner::Task;

/**
 * @brief Make all three priorities ready together and check FIFO and bounded dispatch rounds.
 */
void TestPriorityRounds() {
    constexpr TaskTraits kHigh{.priority_ = TaskPriority::USER_BLOCKING};
    constexpr TaskTraits kLow{.priority_ = TaskPriority::BEST_EFFORT};
    constexpr int        kWorkCount = 23;
    WaitableEvent        entered(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent        release(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent        done(WaitableEvent::ResetMode::MANUAL);
    std::vector<int>     order;
    order.reserve(kWorkCount);
    TaskRunner pool(1, kWorkCount + 1);
    CHECK(pool.TryPost(Task([&] {
        entered.Signal();
        CHECK(release.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(entered.WaitUntil(Deadline::After(5s)));

    const auto sequence = pool.CreateSequencedTaskRunner(kHigh);
    CHECK(sequence);
    const auto far =
        pool.TryPostCancelableAt(Task([] { CHECK(false); }), Deadline::TimePoint::max(), kHigh);
    CHECK(far && far.GetValue().IsPending());
    const auto due    = Deadline::Clock::now();
    const auto record = [&](int value) {
        return Task([&, value] {
            order.push_back(value);
            if (order.size() == kWorkCount) {
                done.Signal();
            }
        });
    };

    // Post lower-priority work first at the same deadline. A canceled sequence head releases
    // both its slot and the sequence's ready index before the worker starts its first claim.
    CHECK(pool.TryPostAt(record(200), due, kLow));
    CHECK(pool.TryPostAt(record(201), due, kLow));
    for (int value = 100; value < 105; ++value) {
        CHECK(pool.TryPostAt(record(value), due));
    }
    const auto canceled = sequence.GetValue().TryPostCancelableAt(
        Task([] { CHECK(false); }), Deadline::TimePoint::min());
    CHECK(canceled.IsPending());
    CHECK(sequence.GetValue().TryPostAt(record(0), due));
    CHECK(canceled.Cancel() && !canceled.IsPending() && !canceled.Cancel());
    for (int value = 1; value < 16; ++value) {
        CHECK(pool.TryPostAt(record(value), due, kHigh));
    }

    release.Signal();
    CHECK(done.WaitUntil(Deadline::After(5s)));
    const std::vector<int> expected{0,   1, 2, 3,  4,  5,  6,  7,  100, 101, 102, 103,
                                    200, 8, 9, 10, 11, 12, 13, 14, 15,  104, 201};
    CHECK(order == expected);
    CHECK(far.GetValue().IsPending() && far.GetValue().Cancel());
}

/**
 * @brief Saturate the blocking workers and queue while ordinary work keeps running.
 */
void TestBlockingGroupIsolation() {
    constexpr TaskTraits kBlocking{
        .priority_  = TaskPriority::BEST_EFFORT,
        .may_block_ = true,
    };
    WaitableEvent blockingEntered(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent releaseBlocking(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent ordinaryDone(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent sequenceDone(WaitableEvent::ResetMode::MANUAL);
    TaskRunner    pool(TaskRunnerOptions{
           .workers_ = 1, .capacity_ = 1, .blocking_workers_ = 1, .blocking_capacity_ = 2});
    const auto    sequence = pool.CreateSequencedTaskRunner(kBlocking);
    CHECK(sequence);
    CHECK(sequence.GetValue().TryPost(Task([&] {
        CHECK(
            pool.IsRunningOnCurrentThread() && sequence.GetValue().RunsTasksInCurrentSequence());
        blockingEntered.Signal();
        CHECK(releaseBlocking.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(blockingEntered.WaitUntil(Deadline::After(5s)));

    CHECK(sequence.GetValue().TryPost(Task([&] {
        CHECK(sequence.GetValue().RunsTasksInCurrentSequence());
        sequenceDone.Signal();
    })));
    const auto pending = pool.TryPostCancelable(Task([] { CHECK(false); }), kBlocking);
    CHECK(pending && pending.GetValue().IsPending());
    Task       rejected([] { CHECK(false); });
    const auto saturated = pool.TryPost(std::move(rejected), kBlocking);
    CHECK(!saturated && saturated.GetError() == std::errc::no_buffer_space && rejected);

    const auto ordinary = pool.TryPost(
        Task([&] {
            CHECK(
                pool.IsRunningOnCurrentThread() &&
                !sequence.GetValue().RunsTasksInCurrentSequence());
            ordinaryDone.Signal();
        }),
        TaskTraits{.priority_ = TaskPriority::USER_BLOCKING});
    CHECK(ordinary && ordinaryDone.WaitUntil(Deadline::After(5s)));
    CHECK(!sequenceDone.WaitUntil(Deadline::After(0s)));
    CHECK(pending.GetValue().Cancel());
    const auto replacement = pool.TryPostCancelable(std::move(rejected), kBlocking);
    CHECK(replacement && !rejected && replacement.GetValue().Cancel());
    releaseBlocking.Signal();
    CHECK(sequenceDone.WaitUntil(Deadline::After(5s)));
}

/**
 * @brief Verify both groups stop accepting posts before capture destruction and drain ready work.
 */
void TestGroupShutdown() {
    constexpr TaskTraits kBlocking{.may_block_ = true};
    WaitableEvent        entered(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent        release(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent        drained(WaitableEvent::ResetMode::MANUAL);
    bool                 captureDestroyed = false;
    TaskRunner           pool(TaskRunnerOptions{
                  .workers_ = 1, .capacity_ = 2, .blocking_workers_ = 1, .blocking_capacity_ = 2});
    CHECK(pool.TryPost(
        Task([&] {
            entered.Signal();
            CHECK(release.WaitUntil(Deadline::After(5s)));
        }),
        kBlocking));
    CHECK(entered.WaitUntil(Deadline::After(5s)));
    CHECK(pool.TryPost(Task([&] { drained.Signal(); }), kBlocking));

    auto       onDiscard = std::shared_ptr<void>(nullptr, [&](void*) noexcept {
        Task       callback([] { CHECK(false); });
        const auto ordinary = pool.TryPost(std::move(callback), TaskTraits{});
        const auto blocking = pool.TryPost(std::move(callback), kBlocking);
        CHECK(!ordinary && ordinary.GetError() == std::errc::operation_canceled);
        CHECK(!blocking && blocking.GetError() == std::errc::operation_canceled && callback);
        pool.Close();
        captureDestroyed = true;
    });
    const auto future    = pool.TryPostCancelableAt(
        Task([held = std::move(onDiscard)] {
            static_cast<void>(held);
            CHECK(false);
        }),
        Deadline::TimePoint::max(),
        TaskTraits{.priority_ = TaskPriority::BEST_EFFORT});
    const auto blockingFuture = pool.TryPostCancelableAt(
        Task([] { CHECK(false); }), Deadline::TimePoint::max(), kBlocking);
    CHECK(future && blockingFuture);
    pool.Close();
    CHECK(captureDestroyed && !future.GetValue().IsPending());
    CHECK(!blockingFuture.GetValue().IsPending() && !blockingFuture.GetValue().Cancel());
    release.Signal();
    CHECK(drained.WaitUntil(Deadline::After(5s)));
}

/**
 * @brief Reject invalid requirements and unavailable workers without consuming callbacks.
 */
void TestRejectedTraits() {
    TaskRunner           pool(1, 2);
    Task                 callback([] { CHECK(false); });
    constexpr TaskTraits kBlocking{.may_block_ = true};
    const auto           unsupported = pool.TryPostCancelable(std::move(callback), kBlocking);
    const auto           unsupportedSequence = pool.CreateSequencedTaskRunner(kBlocking);
    CHECK(!unsupported && unsupported.GetError() == std::errc::operation_not_supported);
    CHECK(
        !unsupportedSequence &&
        unsupportedSequence.GetError() == std::errc::operation_not_supported);
    constexpr TaskTraits kInvalid{.priority_ = static_cast<TaskPriority>(255)};
    const auto           invalid = pool.TryPost(std::move(callback), kInvalid);
    const auto           empty   = pool.TryPost(Task{}, TaskTraits{});
    CHECK(!invalid && invalid.GetError() == std::errc::invalid_argument && callback);
    CHECK(!empty && empty.GetError() == std::errc::invalid_argument);

    try {
        TaskRunner invalidOptions(TaskRunnerOptions{.blocking_workers_ = 1});
        CHECK(false);
    } catch (const std::invalid_argument&) {
    }
}

}  // namespace

/**
 * @brief Run the worker-pool scheduling policy regressions.
 */
void TestTaskSchedulingPolicies() {
    TestPriorityRounds();
    TestBlockingGroupIsolation();
    TestGroupShutdown();
    TestRejectedTraits();
}

}  // namespace XOS::Common::Tests
