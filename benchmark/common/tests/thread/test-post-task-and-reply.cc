/**
 * @file test-post-task-and-reply.cc
 * @brief Verifies bounded reply delivery, ownership transfer, and cancellation.
 */

#include "../../../../common/thread/post-task-and-reply.h"
#include "../../../../common/thread/task-environment.h"
#include "../../../../common/thread/waitable-event.h"
#include "../../../../common/diagnostics/check.h"

#include <chrono>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;
using Task      = RunLoop::Task;
using ResetMode = WaitableEvent::ResetMode;

/**
 * @brief Value that must be constructed directly into the reply's storage.
 */
struct ImmovableValue {
    /**
     * @brief Construct the result in place.
     * @param value Test value to retain.
     */
    explicit ImmovableValue(int value) : value_(value) {
    }

    /**
     * @brief Prevent copying a result.
     * @param other Result that would otherwise be copied.
     */
    ImmovableValue(const ImmovableValue& other) = delete;

    /**
     * @brief Prevent moving a result.
     * @param other Result that would otherwise be moved.
     */
    ImmovableValue(ImmovableValue&& other) = delete;

    /**
     * @brief Value observed on the origin thread.
     */
    const int value_;
};

/**
 * @brief Wait for the previously posted callback of a single-worker pool to finish.
 * @param worker Single-worker runner to synchronize with.
 */
void WaitForWork(TaskRunner& worker) {
    const auto completion = std::make_shared<WaitableEvent>(ResetMode::MANUAL);
    CHECK(worker.TryPost(Task([completion] { completion->Signal(); })));
    CHECK(completion->WaitUntil(Deadline::After(5s)));
}

/**
 * @brief Preserve a reply's slot while the origin fills, and order it at publication.
 */
void CheckReservedDelivery() {
    TaskEnvironment environment(2);
    auto&           origin = environment.GetRunLoop();
    WaitableEvent   started(ResetMode::MANUAL);
    WaitableEvent   release(ResetMode::MANUAL);
    int             step                  = 0;
    int             value                 = 0;
    bool            workerCaptureReleased = false;
    bool            replyCaptureReleased  = false;
    TaskRunner      worker(1, 2);
    auto            workCapture  = std::shared_ptr<void>(nullptr, [&](void*) noexcept {
        CHECK(worker.IsRunningOnCurrentThread());
        workerCaptureReleased = true;
    });
    auto            replyCapture = std::shared_ptr<void>(nullptr, [&](void*) noexcept {
        CHECK(origin.IsOnOwningThread());
        replyCaptureReleased = true;
    });
    const auto      submitted    = PostTaskAndReply(
        worker,
        origin,
        Task([&, held = std::move(workCapture)] {
            static_cast<void>(held);
            started.Signal();
            CHECK(release.WaitUntil(Deadline::After(5s)));
            value = 47;
        }),
        Task([&, held = std::move(replyCapture)] {
            static_cast<void>(held);
            CHECK(++step == 2 && value == 47 && workerCaptureReleased);
            CHECK(origin.IsOnOwningThread() && !worker.IsRunningOnCurrentThread());
        }));
    CHECK(submitted && started.WaitUntil(Deadline::After(5s)));
    CHECK(!submitted.GetValue().IsPending() && !submitted.GetValue().Cancel());
    CHECK(!environment.NextTaskTime());
    CHECK(origin.TryPost(Task([&] { CHECK(++step == 1); })));
    Task rejected([] { CHECK(false); });
    CHECK(!origin.TryPost(std::move(rejected)) && rejected);

    release.Signal();
    WaitForWork(worker);
    // The reply is now ordinary ready work and drains after the task posted before publication.
    origin.QuitWhenIdle();
    CHECK(!replyCaptureReleased && origin.RunUntilIdle() == 2);
    CHECK(step == 2 && replyCaptureReleased);
}

/**
 * @brief Materialize both transferable and immovable results on one worker sequence.
 */
void CheckTypedSequenceReplies() {
    TaskEnvironment      environment(2);
    auto&                origin = environment.GetRunLoop();
    TaskRunner           worker(1, 4);
    const auto           sequence = worker.CreateSequencedTaskRunner();
    std::unique_ptr<int> delivered;
    int                  secondValue = 0;

    CHECK(PostTaskAndReplyWithResult(
        sequence,
        origin,
        OnceCallback<std::unique_ptr<int>()>([&] {
            CHECK(sequence.RunsTasksInCurrentSequence());
            return std::make_unique<int>(19);
        }),
        OnceCallback<void(std::unique_ptr<int>)>([&](std::unique_ptr<int> value) {
            CHECK(origin.IsOnOwningThread() && !sequence.RunsTasksInCurrentSequence());
            delivered = std::move(value);
        })));
    CHECK(PostTaskAndReplyWithResult(
        sequence,
        origin,
        OnceCallback<ImmovableValue()>([] { return ImmovableValue(23); }),
        OnceCallback<void(const ImmovableValue&)>([&](const ImmovableValue& value) {
            CHECK(delivered && *delivered == 19);
            secondValue = value.value_;
        })));
    WaitForWork(worker);
    CHECK(origin.RunUntilIdle() == 2 && secondValue == 23);
}

/**
 * @brief Release the origin slot after a destination rejection or a pending work cancellation.
 */
void CheckQueueRejectionAndCancellation() {
    TaskEnvironment environment(1);
    auto&           origin = environment.GetRunLoop();
    WaitableEvent   started(ResetMode::MANUAL);
    WaitableEvent   release(ResetMode::MANUAL);
    TaskRunner      worker(1, 1);
    const auto      never = [] { CHECK(false); };
    CHECK(
        PostTaskAndReply(worker, origin, Task{}, Task(never)).GetError() ==
        std::errc::invalid_argument);
    CHECK(
        PostTaskAndReply(worker, origin, Task(never), Task{}).GetError() ==
        std::errc::invalid_argument);
    CHECK(
        PostTaskAndReplyWithResult(
            worker, origin, OnceCallback<int()>{}, OnceCallback<void(int)>([](int) {
                CHECK(false);
            }))
            .GetError() == std::errc::invalid_argument);
    CHECK(
        PostTaskAndReplyWithResult(
            worker,
            origin,
            OnceCallback<int()>([] {
                CHECK(false);
                return 0;
            }),
            OnceCallback<void(int)>{})
            .GetError() == std::errc::invalid_argument);
    CHECK(!environment.NextTaskTime());
    CHECK(origin.TryPost(Task([] {})));
    const auto fullOrigin = PostTaskAndReply(worker, origin, Task(never), Task(never));
    CHECK(!fullOrigin && fullOrigin.GetError() == std::errc::no_buffer_space);
    CHECK(origin.RunUntilIdle() == 1);

    const auto unsupported =
        PostTaskAndReply(worker, origin, Task(never), Task(never), TaskTraits{.may_block_ = true});
    CHECK(!unsupported && unsupported.GetError() == std::errc::operation_not_supported);
    const auto expired = PostTaskAndReply(SequencedTaskRunner{}, origin, Task(never), Task(never));
    CHECK(!expired && expired.GetError() == std::errc::operation_canceled);
    std::thread foreign([&] {
        const auto denied = PostTaskAndReply(worker, origin, Task(never), Task(never));
        CHECK(!denied && denied.GetError() == std::errc::operation_not_permitted);
    });
    foreign.join();

    CHECK(worker.TryPost(Task([&] {
        started.Signal();
        CHECK(release.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(started.WaitUntil(Deadline::After(5s)));
    const auto fill = worker.TryPostCancelable(Task(never));
    CHECK(fill);
    auto       onRejected = std::shared_ptr<void>(nullptr, [&](void*) noexcept {
        // A capture may post back as its reservation is released on failed submission.
        CHECK(origin.TryPost(Task([] {})));
    });
    const auto fullWorker =
        PostTaskAndReply(worker, origin, Task(never), Task([held = std::move(onRejected)] {
                             static_cast<void>(held);
                             CHECK(false);
                         }));
    CHECK(!fullWorker && fullWorker.GetError() == std::errc::no_buffer_space);
    CHECK(origin.RunUntilIdle() == 1 && fill.Cancel());

    const auto queued = PostTaskAndReply(worker, origin, Task(never), Task(never));
    CHECK(queued && queued.GetValue().IsPending());
    Task rejected(never);
    CHECK(!origin.TryPost(std::move(rejected)) && rejected);
    std::thread cancel([&] { CHECK(queued.GetValue().Cancel()); });
    cancel.join();
    CHECK(!queued.GetValue().IsPending() && !environment.NextTaskTime());
    CHECK(origin.TryPost(Task([] {})) && origin.RunUntilIdle() == 1);

    const auto skipped = PostTaskAndReply(
        worker,
        origin,
        Task(never),
        Task(never),
        TaskTraits{.shutdown_behavior_ = TaskShutdownBehavior::SKIP_ON_SHUTDOWN});
    CHECK(skipped && skipped.GetValue().IsPending());
    worker.Close();
    CHECK(!skipped.GetValue().IsPending() && !environment.NextTaskTime());
    CHECK(origin.TryPost(Task([] {})) && origin.RunUntilIdle() == 1);
    release.Signal();
}

/**
 * @brief Reclaim an unpublished reply when the worker throws.
 */
void CheckWorkerException() {
    RunLoop                  origin(1);
    TaskRunner               worker(1, 2);
    auto                     callbackCapture = std::make_shared<int>(31);
    const std::weak_ptr<int> retained        = callbackCapture;
    CHECK(PostTaskAndReplyWithResult(
        worker,
        origin,
        OnceCallback<std::unique_ptr<int>()>([]() -> std::unique_ptr<int> {
            throw std::runtime_error("failed background reply task");
        }),
        OnceCallback<void(std::unique_ptr<int>)>([held = std::move(callbackCapture)](auto) {
            static_cast<void>(held);
            CHECK(false);
        })));
    WaitForWork(worker);
    CHECK(retained.expired() && origin.RunUntilIdle() == 0);
    CHECK(origin.TryPost(Task([] {})) && origin.RunUntilIdle() == 1);
}

/**
 * @brief Drop reply captures promptly when the origin dies while its work is active.
 */
void CheckOriginDestroyedBeforePublication() {
    auto                     origin = std::make_unique<RunLoop>(1);
    WaitableEvent            started(ResetMode::MANUAL);
    WaitableEvent            release(ResetMode::MANUAL);
    TaskRunner               worker(1, 2);
    auto                     capture   = std::make_shared<int>(37);
    const std::weak_ptr<int> retained  = capture;
    const auto               submitted = PostTaskAndReply(
        worker,
        *origin,
        Task([&] {
            started.Signal();
            CHECK(release.WaitUntil(Deadline::After(5s)));
        }),
        Task([held = std::move(capture)] {
            static_cast<void>(held);
            CHECK(false);
        }));
    CHECK(submitted && started.WaitUntil(Deadline::After(5s)) && !retained.expired());
    origin.reset();
    CHECK(retained.expired());
    release.Signal();
    WaitForWork(worker);
}

/**
 * @brief Reserve a reply on a pooled sequence even when it also runs the background work.
 */
void CheckPooledOrigin() {
    TaskRunner    worker(1, 2);
    const auto    sequence = worker.CreateSequencedTaskRunner();
    WaitableEvent delivered(ResetMode::MANUAL);
    int           step = 0;

    // Only the executing sequence may reserve its own reply.
    const auto wrong = PostTaskAndReply(sequence, sequence, Task([] {}), Task([] {}));
    CHECK(!wrong && wrong.GetError() == std::errc::operation_not_permitted);
    CHECK(sequence.TryPost(Task([&] {
        CHECK(++step == 1);
        CHECK(PostTaskAndReplyWithResult(
            sequence,
            sequence,
            OnceCallback<ImmovableValue()>([&] {
                CHECK(sequence.RunsTasksInCurrentSequence());
                return ImmovableValue(++step);
            }),
            OnceCallback<void(const ImmovableValue&)>([&](const ImmovableValue& result) {
                CHECK(sequence.RunsTasksInCurrentSequence() && result.value_ == 2);
                CHECK(++step == 3);
                delivered.Signal();
            })));
    })));
    CHECK(delivered.WaitUntil(Deadline::After(5s)));
    CHECK(worker.Shutdown() && step == 3);
}

}  // namespace

/**
 * @brief Run task and reply acceptance, delivery, and teardown regressions.
 */
void TestPostTaskAndReply() {
    CheckReservedDelivery();
    CheckTypedSequenceReplies();
    CheckQueueRejectionAndCancellation();
    CheckWorkerException();
    CheckOriginDestroyedBeforePublication();
    CheckPooledOrigin();
}

}  // namespace XOS::Common::Tests
