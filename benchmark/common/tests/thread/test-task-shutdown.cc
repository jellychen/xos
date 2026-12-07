/**
 * @file test-task-shutdown.cc
 * @brief Verifies shutdown policies for pending work, active work and concurrent waiters.
 */

#include "../../../../common/thread/task-runner.h"
#include "../../../../common/thread/waitable-event.h"
#include "../../../../common/diagnostics/check.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;
using Task      = TaskRunner::Task;
using ResetMode = WaitableEvent::ResetMode;

/**
 * @brief Discard pending skip and continue work, and wait for required work in both groups.
 */
void CheckMixedShutdown() {
    constexpr TaskTraits kSkip{
        .may_block_ = true, .shutdown_behavior_ = TaskShutdownBehavior::SKIP_ON_SHUTDOWN};
    constexpr TaskTraits kContinue{
        .shutdown_behavior_ = TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN};
    WaitableEvent skipCaptureEntered(ResetMode::MANUAL);
    WaitableEvent releaseSkipCapture(ResetMode::MANUAL);
    WaitableEvent continueEntered(ResetMode::MANUAL);
    WaitableEvent releaseContinue(ResetMode::MANUAL);
    WaitableEvent continueFinished(ResetMode::MANUAL);
    WaitableEvent policyPublished(ResetMode::MANUAL);
    WaitableEvent blockEntered(ResetMode::MANUAL);
    WaitableEvent releaseBlock(ResetMode::MANUAL);
    WaitableEvent primaryDone(ResetMode::MANUAL);
    WaitableEvent secondaryDone(ResetMode::MANUAL);

    TaskRunner pool(TaskRunnerOptions{
        .workers_ = 1, .capacity_ = 4, .blocking_workers_ = 1, .blocking_capacity_ = 4});
    const auto blockSequence = pool.CreateSequencedTaskRunner(
        TaskTraits{.priority_ = TaskPriority::BEST_EFFORT, .may_block_ = true});
    const auto continueSequence = pool.CreateSequencedTaskRunner(kContinue);
    CHECK(blockSequence && continueSequence);

    // Hold a running skip task in its capture destructor, after its callback has returned.
    auto capture = std::shared_ptr<void>(nullptr, [&](void*) noexcept {
        CHECK(pool.IsRunningOnCurrentThread());
        skipCaptureEntered.Signal();
        CHECK(releaseSkipCapture.WaitUntil(Deadline::After(5s)));
    });
    CHECK(pool.TryPost(Task([held = std::move(capture)] { static_cast<void>(held); }), kSkip));
    CHECK(skipCaptureEntered.WaitUntil(Deadline::After(5s)));
    CHECK(continueSequence.GetValue().TryPost(Task([&] {
        continueEntered.Signal();
        CHECK(releaseContinue.WaitUntil(Deadline::After(5s)));
        continueFinished.Signal();
    })));
    CHECK(continueEntered.WaitUntil(Deadline::After(5s)));

    // The blocking group can drain required work while an ordinary worker continues.
    CHECK(blockSequence.GetValue().TryPost(Task([&] {
        blockEntered.Signal();
        CHECK(releaseBlock.WaitUntil(Deadline::After(5s)));
        throw std::runtime_error("shutdown accounts for a failed blocking callback");
    })));
    const auto pendingContinue =
        continueSequence.GetValue().TryPostCancelable(Task([] { CHECK(false); }));
    CHECK(pendingContinue.IsPending());
    const auto tooLate = blockSequence.GetValue().TryPostCancelableAt(
        Task([] { CHECK(false); }), Deadline::TimePoint::max());
    CHECK(tooLate.IsPending());

    auto       onDiscard   = std::shared_ptr<void>(nullptr, [&](void*) noexcept {
        // Both queues have applied the policy before either callback is destroyed.
        CHECK(!pendingContinue.IsPending() && !pendingContinue.Cancel());
        CHECK(!tooLate.IsPending() && !tooLate.Cancel());
        policyPublished.Signal();
    });
    const auto pendingSkip = pool.TryPostCancelable(
        Task([held = std::move(onDiscard)] {
            static_cast<void>(held);
            CHECK(false);
        }),
        kSkip);
    CHECK(pendingSkip && pendingSkip.GetValue().IsPending());

    std::thread primary([&] {
        CHECK(pool.Shutdown());
        primaryDone.Signal();
    });
    CHECK(policyPublished.WaitUntil(Deadline::After(5s)));
    std::thread secondary([&] {
        CHECK(pool.Shutdown());
        secondaryDone.Signal();
    });
    CHECK(!primaryDone.WaitUntil(Deadline::After(0s)));
    CHECK(!pendingSkip.GetValue().IsPending() && !pendingSkip.GetValue().Cancel());
    Task rejected([] { CHECK(false); });
    CHECK(!blockSequence.GetValue().TryPost(std::move(rejected)) && rejected);

    releaseSkipCapture.Signal();
    CHECK(blockEntered.WaitUntil(Deadline::After(5s)));
    CHECK(!primaryDone.WaitUntil(Deadline::After(0s)));
    CHECK(!secondaryDone.WaitUntil(Deadline::After(0s)));
    releaseBlock.Signal();
    CHECK(primaryDone.WaitUntil(Deadline::After(5s)));
    CHECK(secondaryDone.WaitUntil(Deadline::After(5s)));
    CHECK(!continueFinished.WaitUntil(Deadline::After(0s)));
    CHECK(pool.Shutdown());
    releaseContinue.Signal();
    primary.join();
    secondary.join();
}

/**
 * @brief Cancel the last drainable task while all available workers are continuing.
 */
void CheckCancellationReleasesWaiter() {
    constexpr TaskTraits kContinue{
        .shutdown_behavior_ = TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN};
    constexpr TaskTraits kSkip{.shutdown_behavior_ = TaskShutdownBehavior::SKIP_ON_SHUTDOWN};
    WaitableEvent        active(ResetMode::MANUAL);
    WaitableEvent        release(ResetMode::MANUAL);
    WaitableEvent        closed(ResetMode::MANUAL);
    WaitableEvent        done(ResetMode::MANUAL);
    TaskRunner           pool(1, 2);
    CHECK(pool.TryPost(
        Task([&] {
            active.Signal();
            CHECK(release.WaitUntil(Deadline::After(5s)));
        }),
        kContinue));
    CHECK(active.WaitUntil(Deadline::After(5s)));
    const auto blocker =
        pool.CreateSequencedTaskRunner().TryPostCancelable(Task([] { CHECK(false); }));
    CHECK(blocker.IsPending());
    auto onDiscard = std::shared_ptr<void>(nullptr, [&](void*) noexcept { closed.Signal(); });
    CHECK(pool.TryPost(
        Task([held = std::move(onDiscard)] {
            static_cast<void>(held);
            CHECK(false);
        }),
        kSkip));

    std::thread waiter([&] {
        CHECK(pool.Shutdown());
        done.Signal();
    });
    CHECK(closed.WaitUntil(Deadline::After(5s)) && blocker.IsPending());
    CHECK(!done.WaitUntil(Deadline::After(0s)));
    CHECK(blocker.Cancel() && !blocker.IsPending());
    CHECK(done.WaitUntil(Deadline::After(5s)));
    release.Signal();
    waiter.join();
}

/**
 * @brief Keep deadline and FIFO order across shutdown policies before closure.
 */
void CheckOpenQueueOrdering() {
    constexpr TaskTraits kSkip{.shutdown_behavior_ = TaskShutdownBehavior::SKIP_ON_SHUTDOWN};
    constexpr TaskTraits kContinue{
        .shutdown_behavior_ = TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN};
    WaitableEvent      entered(ResetMode::MANUAL);
    WaitableEvent      release(ResetMode::MANUAL);
    WaitableEvent      done(ResetMode::MANUAL);
    std::array<int, 3> order{};
    std::size_t        taken = 0;
    TaskRunner         pool(1, 3);
    CHECK(pool.TryPost(Task([&] {
        const auto result = pool.Shutdown();
        CHECK(!result && result.GetError() == std::errc::resource_deadlock_would_occur);
        entered.Signal();
        CHECK(release.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(entered.WaitUntil(Deadline::After(5s)));
    const auto due = Deadline::Clock::now();
    CHECK(pool.TryPostAt(Task([&] { order.at(taken++) = 1; }), due, kSkip));
    CHECK(pool.TryPostAt(Task([&] { order.at(taken++) = 2; }), due));
    CHECK(pool.TryPostAt(
        Task([&] {
            order.at(taken++) = 3;
            done.Signal();
        }),
        due,
        kContinue));
    release.Signal();
    CHECK(done.WaitUntil(Deadline::After(5s)));
    CHECK(pool.Shutdown());
    CHECK((order == std::array{1, 2, 3}));

    constexpr TaskTraits kInvalid{.shutdown_behavior_ = static_cast<TaskShutdownBehavior>(255)};
    Task                 retained([] { CHECK(false); });
    const auto           invalid  = pool.TryPost(std::move(retained), kInvalid);
    const auto           sequence = pool.CreateSequencedTaskRunner(kInvalid);
    CHECK(!invalid && invalid.GetError() == std::errc::invalid_argument && retained);
    CHECK(!sequence && sequence.GetError() == std::errc::invalid_argument);
}

}  // namespace

/**
 * @brief Run the task runner shutdown behavior regressions.
 */
void TestTaskShutdown() {
    CheckMixedShutdown();
    CheckCancellationReleasesWaiter();
    CheckOpenQueueOrdering();
}

}  // namespace XOS::Common::Tests
