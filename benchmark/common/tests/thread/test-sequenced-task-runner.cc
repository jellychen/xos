/**
 * @file test-sequenced-task-runner.cc
 * @brief Exercises serialization, shared capacity, cancellation and shutdown on pooled sequences.
 */

#include "../../../../common/thread/sequenced-task-runner.h"
#include "../../../../common/thread/task-runner.h"
#include "../../../../common/thread/waitable-event.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/memory/weak-ptr-factory.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;
using Task = SequencedTaskRunner::Task;

/**
 * @brief Keep one sequence busy while an independent sequence and plain task use the other worker.
 */
void TestSequenceIsolation() {
    WaitableEvent entered(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent release(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent peerDone(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent plainDone(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent sequenceDone(WaitableEvent::ResetMode::MANUAL);
    int           step = 0;
    TaskRunner    pool(2, 4);
    const auto    sequence = pool.CreateSequencedTaskRunner();
    const auto    copy     = sequence;
    const auto    peer     = pool.CreateSequencedTaskRunner();
    CHECK(!sequence.RunsTasksInCurrentSequence());

    // The deleter runs during exception unwinding and shares memory with the next task.
    auto finish = [&sequence](int* state) noexcept {
        CHECK(sequence.RunsTasksInCurrentSequence() && *state == 1);
        *state = 2;
    };
    std::unique_ptr<int, decltype(finish)> captured(&step, finish);
    const auto                             active =
        sequence.TryPostCancelable(Task([&, captured = std::move(captured)]() mutable {
            CHECK(sequence.RunsTasksInCurrentSequence() && copy.RunsTasksInCurrentSequence());
            CHECK(pool.IsRunningOnCurrentThread() && !peer.RunsTasksInCurrentSequence());
            CHECK(++*captured == 1);
            entered.Signal();
            CHECK(release.WaitUntil(Deadline::After(5s)));
            throw std::runtime_error("sequence survives an exception");
        }));
    CHECK(entered.WaitUntil(Deadline::After(5s)));
    CHECK(active && !active.IsPending() && !active.Cancel());

    CHECK(copy.TryPost(
        Task([&] { CHECK(sequence.RunsTasksInCurrentSequence() && ++step == 3); })));
    CHECK(sequence.TryPost(Task([&] {
        CHECK(sequence.RunsTasksInCurrentSequence() && ++step == 4);
        sequenceDone.Signal();
    })));
    CHECK(peer.TryPost(Task([&] {
        CHECK(peer.RunsTasksInCurrentSequence() && !sequence.RunsTasksInCurrentSequence());
        peerDone.Signal();
    })));
    CHECK(pool.TryPost(Task([&] {
        CHECK(pool.IsRunningOnCurrentThread() && !sequence.RunsTasksInCurrentSequence());
        CHECK(!peer.RunsTasksInCurrentSequence());
        plainDone.Signal();
    })));

    CHECK(peerDone.WaitUntil(Deadline::After(5s)));
    CHECK(plainDone.WaitUntil(Deadline::After(5s)));
    CHECK(!sequenceDone.WaitUntil(Deadline::After(0s)));
    release.Signal();
    CHECK(sequenceDone.WaitUntil(Deadline::After(5s)) && step == 4);
}

/**
 * @brief Force a sequence to migrate while preserving memory visibility and weak pointer binding.
 */
void TestSequenceMigration() {
    WaitableEvent       firstEntered(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent       releaseFirst(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent       peerEntered(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent       releasePeer(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent       plainEntered(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent       releasePlain(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent       done(WaitableEvent::ResetMode::MANUAL);
    std::thread::id     firstWorker;
    int                 value = 0;
    WeakPtrFactory<int> factory(&value);
    const auto          reference = factory.GetWeakPtr();
    TaskRunner          pool(2, 4);
    const auto          sequence = pool.CreateSequencedTaskRunner();
    const auto          peer     = pool.CreateSequencedTaskRunner();
    CHECK(sequence.TryPost(Task([&] {
        firstWorker = std::this_thread::get_id();
        value       = 47;
        CHECK(reference.Get() == &value);
        firstEntered.Signal();
        CHECK(releaseFirst.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(firstEntered.WaitUntil(Deadline::After(5s)));
    CHECK(peer.TryPost(Task([&] {
        peerEntered.Signal();
        CHECK(releasePeer.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(peerEntered.WaitUntil(Deadline::After(5s)));

    // This task is queued first, so it occupies the original worker while the peer releases.
    CHECK(pool.TryPost(Task([&] {
        CHECK(std::this_thread::get_id() == firstWorker);
        plainEntered.Signal();
        CHECK(releasePlain.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(sequence.TryPost(Task([&] {
        CHECK(sequence.RunsTasksInCurrentSequence());
        CHECK(std::this_thread::get_id() != firstWorker && *reference == 47);
        factory.InvalidateWeakPtrs();
        CHECK(reference.WasInvalidated());
        done.Signal();
    })));

    releaseFirst.Signal();
    CHECK(plainEntered.WaitUntil(Deadline::After(5s)));
    releasePeer.Signal();
    CHECK(done.WaitUntil(Deadline::After(5s)));
    CHECK(!reference.MaybeValid());
    releasePlain.Signal();
}

/**
 * @brief Cancel pending sequence work in a full pool and reuse its slot from a capture destructor.
 */
void TestSequenceCancellationAndCapacity() {
    WaitableEvent entered(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent release(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent replacementDone(WaitableEvent::ResetMode::MANUAL);
    TaskRunner    pool(1, 2);
    const auto    sequence = pool.CreateSequencedTaskRunner();
    CHECK(sequence.TryPost(Task([&] {
        entered.Signal();
        CHECK(release.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(entered.WaitUntil(Deadline::After(5s)));

    std::shared_ptr<void> onCancel(nullptr, [&](void*) noexcept {
        CHECK(!sequence.RunsTasksInCurrentSequence());
        CHECK(sequence.TryPost(Task([&] { replacementDone.Signal(); })));
    });
    const auto            ticket = sequence.TryPostCancelable(Task([held = std::move(onCancel)] {
        static_cast<void>(held);
        CHECK(false);
    }));
    CHECK(ticket && ticket.IsPending());
    CHECK(pool.TryPost(Task([] {})));
    Task rejected([] { CHECK(false); });
    CHECK(!sequence.TryPost(std::move(rejected)) && rejected);
    CHECK(!pool.TryPost(std::move(rejected)) && rejected);

    CHECK(ticket.Cancel() && !ticket.Cancel() && !ticket.IsPending());
    release.Signal();
    CHECK(replacementDone.WaitUntil(Deadline::After(5s)));
}

/**
 * @brief Verify a new earlier deadline wakes the pool and equal deadlines keep FIFO order.
 */
void TestSequenceDeadlines() {
    WaitableEvent done(WaitableEvent::ResetMode::MANUAL);
    TaskRunner    pool(2, 6);
    const auto    sequence = pool.CreateSequencedTaskRunner();
    const auto    far =
        sequence.TryPostCancelableAt(Task([] { CHECK(false); }), Deadline::TimePoint::max());
    const auto displaced = sequence.TryPostCancelableAt(
        Task([] { CHECK(false); }), Deadline::After(10s).GetTimePoint());
    CHECK(far && displaced.Cancel());

    int step = 0;
    CHECK(sequence.TryPost(Task([&] { CHECK(++step == 1); })));
    const auto due = Deadline::After(8ms).GetTimePoint();
    CHECK(sequence.TryPostAt(
        Task([&] { CHECK(Deadline::Clock::now() >= due && ++step == 2); }), due));
    CHECK(sequence.TryPostAt(
        Task([&] {
            CHECK(++step == 3);
            done.Signal();
        }),
        due));
    CHECK(done.WaitUntil(Deadline::After(5s)) && step == 3);
    CHECK(far.IsPending());
    pool.Close();
    CHECK(!far.IsPending() && !far.Cancel());
}

/**
 * @brief Drain ready tasks on a busy sequence, reject later work and release future callbacks.
 */
void TestSequenceShutdown() {
    WaitableEvent       entered(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent       requestClose(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent       closed(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent       release(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent       drained(WaitableEvent::ResetMode::MANUAL);
    SequencedTaskRunner outlivesPool;
    TaskTicket          ready;
    {
        TaskRunner pool(3, 4);
        outlivesPool = pool.CreateSequencedTaskRunner();
        CHECK(outlivesPool.TryPost(Task([&] {
            entered.Signal();
            CHECK(requestClose.WaitUntil(Deadline::After(5s)));
            pool.Close();
            closed.Signal();
            CHECK(release.WaitUntil(Deadline::After(5s)));
        })));
        CHECK(entered.WaitUntil(Deadline::After(5s)));

        auto       capture = std::make_shared<int>(1);
        const auto weak    = std::weak_ptr<int>(capture);
        const auto future  = outlivesPool.TryPostCancelableAt(
            Task([held = std::move(capture)] {
                static_cast<void>(held);
                CHECK(false);
            }),
            Deadline::TimePoint::max());
        ready = outlivesPool.TryPostCancelable(Task([&] { drained.Signal(); }));
        CHECK(future && ready);
        requestClose.Signal();
        CHECK(closed.WaitUntil(Deadline::After(5s)));
        CHECK(weak.expired() && !future.IsPending() && !future.Cancel());
        CHECK(ready.IsPending());
        Task rejected([] { CHECK(false); });
        CHECK(!outlivesPool.TryPost(std::move(rejected)) && rejected);
        release.Signal();
    }
    CHECK(drained.WaitUntil(Deadline::After(0s)));
    CHECK(!ready.IsPending() && !ready.Cancel());
    Task rejected([] { CHECK(false); });
    CHECK(!outlivesPool.TryPostCancelable(std::move(rejected)) && rejected);
}

/**
 * @brief Race cancellation against the worker that becomes eligible when a sequence unblocks.
 */
void TestSequenceClaimRaces() {
    TaskRunner pool(3, 4);
    const auto sequence = pool.CreateSequencedTaskRunner();
    for (int iteration = 0; iteration < 64; ++iteration) {
        WaitableEvent gate(WaitableEvent::ResetMode::MANUAL);
        const auto    finished = std::make_shared<WaitableEvent>(WaitableEvent::ResetMode::MANUAL);
        std::atomic<bool> executed{false};
        CHECK(sequence.TryPost(Task([&] { CHECK(gate.WaitUntil(Deadline::After(5s))); })));
        const auto ticket =
            sequence.TryPostCancelable(Task([&] { CHECK(!executed.exchange(true)); }));
        CHECK(ticket);
        CHECK(sequence.TryPost(Task([finished] { finished->Signal(); })));
        bool        canceled = false;
        std::thread contender([&] {
            if (iteration % 2 == 0) {
                gate.Signal();
                canceled = ticket.Cancel();
            } else {
                canceled = ticket.Cancel();
                gate.Signal();
            }
        });
        contender.join();
        CHECK(finished->WaitUntil(Deadline::After(5s)));
        CHECK(canceled != executed.load() && !ticket.IsPending());
    }
}

/**
 * @brief Let accepted work retain its sequence after the caller drops the last posting handle.
 */
void TestSequenceWithoutHandle() {
    WaitableEvent gate(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent done(WaitableEvent::ResetMode::MANUAL);
    TaskRunner    pool(2, 4);
    {
        auto sequence = pool.CreateSequencedTaskRunner();
        CHECK(sequence.TryPost(Task([&] { CHECK(gate.WaitUntil(Deadline::After(5s))); })));
        CHECK(sequence.TryPost(Task([&] { done.Signal(); })));
    }
    gate.Signal();
    CHECK(done.WaitUntil(Deadline::After(5s)));
}

}  // namespace

/**
 * @brief Run the shared worker sequence regressions.
 */
void TestSequencedTaskRunner() {
    TestSequenceIsolation();
    TestSequenceMigration();
    TestSequenceCancellationAndCapacity();
    TestSequenceDeadlines();
    TestSequenceShutdown();
    TestSequenceClaimRaces();
    TestSequenceWithoutHandle();
}

}  // namespace XOS::Common::Tests
