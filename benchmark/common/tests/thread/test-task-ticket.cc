/**
 * @file test-task-ticket.cc
 * @brief Exercises resource release, ticket lifetime and cancel-versus-dispatch races.
 */

#include "../../../../common/thread/run-loop.h"
#include "../../../../common/thread/task-queue.h"
#include "../../../../common/thread/task-runner.h"
#include "../../../../common/thread/waitable-event.h"
#include "../../../../common/diagnostics/check.h"

#include <cstddef>
#include <memory>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Verify that cancellation releases captures and capacity before a deadline.
 */
void CheckCancelReclaimsCapacity() {
    RunLoop                  loop(1);
    auto                     captured = std::make_shared<int>(7);
    const std::weak_ptr<int> retained = captured;
    const auto               first    = loop.TryPostCancelableAt(
        RunLoop::Task([value = std::move(captured)] { CHECK(!value); }),
        Deadline::TimePoint::max());
    CHECK(first && first.IsPending());

    int           count = 0;
    RunLoop::Task replacement([&count] { ++count; });
    CHECK(!loop.TryPostCancelable(std::move(replacement)) && replacement);
    const auto alias = first;
    CHECK(alias.Cancel() && retained.expired() && !first.IsPending() && !first.Cancel());

    const auto second = loop.TryPostCancelable(std::move(replacement));
    CHECK(second && !first.Cancel());
    CHECK(loop.RunUntilIdle() == 1 && count == 1);
    CHECK(!second.IsPending() && !second.Cancel());
}

/**
 * @brief Verify owner release and rejection with tickets that remain alive.
 */
void CheckTicketOutlivesRunner() {
    TaskTicket ticket;
    const auto capture = std::make_shared<int>(9);
    {
        TaskRunner runner(1, 1);
        ticket = runner.TryPostCancelableAt(
            TaskRunner::Task([capture] { CHECK(!capture); }), Deadline::TimePoint::max());
        CHECK(ticket && ticket.IsPending() && capture.use_count() == 2);
    }
    CHECK(ticket && !ticket.IsPending() && !ticket.Cancel());
    CHECK(capture.use_count() == 1);
}

/**
 * @brief Assert that a canceled or claimed callback always has exactly one winning side.
 */
void CheckCancelRacesClaim() {
    constexpr std::size_t kRounds = 512;
    TaskQueue             queue(1);
    WaitableEvent         posted(WaitableEvent::ResetMode::AUTOMATIC);
    WaitableEvent         dispatched(WaitableEvent::ResetMode::AUTOMATIC);
    unsigned int          runs = 0;

    // Publish the task before racing cancel with claim. Observe the count only after dispatch.
    std::thread consumer([&] {
        for (std::size_t round = 0; round < kRounds; ++round) {
            posted.Wait();
            if (auto task = queue.TryTake()) {
                std::move(task).Run();
            }
            dispatched.Signal();
        }
    });
    for (std::size_t round = 0; round < kRounds; ++round) {
        runs              = 0;
        const auto ticket = queue.TryPostCancelable(TaskQueue::Task([&runs] { ++runs; }));
        CHECK(ticket);
        posted.Signal();
        const bool canceled = ticket.Cancel();
        dispatched.Wait();
        CHECK(runs == (canceled ? 0u : 1u));
        CHECK(!ticket.IsPending() && !queue.NextDeadline());
    }
    consumer.join();
}

/**
 * @brief Verify that shutdown excludes all discarded work before invoking reentrant destructors.
 */
void CheckShutdownPublishesPolicyBeforeCleanup() {
    TaskQueue            queue(2);
    TaskTicket           later;
    bool                 reentered = false;
    std::shared_ptr<int> capture(new int(0), [&](int* value) noexcept {
        delete value;
        reentered = true;
        CHECK(!queue.TryTake() && !queue.NextDeadline());
        CHECK(!later.IsPending() && !later.Cancel());
        queue.CloseAndDiscard();
    });
    CHECK(queue.TryPost(TaskQueue::Task([keep = std::move(capture)] { CHECK(!keep); })));
    later = queue.TryPostCancelable(TaskQueue::Task([] { CHECK(false); }));
    CHECK(later.IsPending());

    // A reentrant destructor observes the new close policy before the second node is detached.
    queue.CloseAndDiscard();
    CHECK(reentered && !queue.WaitTake());
}

}  // namespace

/**
 * @brief Exercise task cancellation through queue, owner-thread loop and worker runner.
 */
void TestTaskTickets() {
    CheckCancelReclaimsCapacity();
    CheckTicketOutlivesRunner();
    CheckCancelRacesClaim();
    CheckShutdownPublishesPolicyBeforeCleanup();
}

}  // namespace XOS::Common::Tests
