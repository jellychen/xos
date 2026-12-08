/**
 * @file test-bind-weak.cc
 * @brief Checks weakly bound callbacks and their use as task replies.
 */

#include "../../../../common/functional/bind-weak.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/memory/weak-ptr-factory.h"
#include "../../../../common/thread/post-task-and-reply.h"
#include "../../../../common/thread/task-environment.h"
#include "../../../../common/thread/waitable-event.h"

#include <chrono>
#include <memory>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Receiver that exposes move-only and repeated bound arguments.
 */
class WeakReceiver final {
public:

    /**
     * @brief Bind observations to the test's result counter.
     * @param total Counter updated by live callbacks on the origin sequence.
     */
    explicit WeakReceiver(int& total) : total_(total) {
    }

    /**
     * @brief Consume an owned one-shot argument.
     * @param amount Value transferred by a task callback.
     */
    void Consume(std::unique_ptr<int> amount) {
        total_ += *amount;
    }

    /**
     * @brief Increment the retained argument so successive invocations observe its state.
     * @param amount Argument stored by the repeating callback.
     */
    void Accumulate(int& amount) {
        total_ += amount++;
    }

    /**
     * @brief Obtain a non-owning reference for a posted callback.
     * @return Reference in the current generation.
     */
    [[nodiscard]] WeakPtr<WeakReceiver> GetWeakPtr() {
        return factory_.GetWeakPtr();
    }

private:

    // The factory is destroyed before the receiver's observed state is released.
    int&                         total_;
    WeakPtrFactory<WeakReceiver> factory_{this};
};

/**
 * @brief Invoke live weak bindings and skip a reply whose receiver was destroyed while queued.
 */
void CheckWeakTaskAndReply() {
    TaskEnvironment environment(2);
    auto&           origin   = environment.GetRunLoop();
    int             total    = 0;
    auto            receiver = std::make_unique<WeakReceiver>(total);
    const auto      weak     = receiver->GetWeakPtr();
    CHECK(origin.TryPost(BindWeakOnce(weak, &WeakReceiver::Consume, std::make_unique<int>(7))));
    CHECK(origin.RunUntilIdle() == 1 && total == 7);

    const auto repeating = BindWeakRepeating(weak, &WeakReceiver::Accumulate, 2);
    repeating.Run();
    repeating.Run();
    CHECK(total == 12);
    const auto empty = BindWeakOnce(
        weak,
        static_cast<void (WeakReceiver::*)(std::unique_ptr<int>)>(nullptr),
        std::make_unique<int>(1));
    CHECK(!empty);
    const auto emptyRepeating =
        BindWeakRepeating(weak, static_cast<void (WeakReceiver::*)(int&)>(nullptr), 1);
    CHECK(!emptyRepeating);

    const auto finished = std::make_shared<WaitableEvent>(WaitableEvent::ResetMode::MANUAL);
    TaskRunner worker(1, 2);
    CHECK(PostTaskAndReply(
        worker,
        origin,
        RunLoop::Task([] {}),
        BindWeakOnce(weak, &WeakReceiver::Consume, std::make_unique<int>(31))));
    CHECK(worker.TryPost(RunLoop::Task([finished] { finished->Signal(); })));
    CHECK(finished->WaitUntil(Deadline::After(5s)));
    CHECK(environment.NextTaskTime());
    receiver.reset();
    repeating.Run();
    CHECK(origin.RunUntilIdle() == 1 && total == 12 && weak.WasInvalidated());
}

}  // namespace

/**
 * @brief Run weak binding regressions.
 */
void TestBindWeak() {
    CheckWeakTaskAndReply();
}

}  // namespace XOS::Common::Tests
