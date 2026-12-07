/**
 * @file test-cancelable-callback.cc
 * @brief Exercises callback cancellation, generation replacement and reentrant dispatch.
 */

#include "../../../../common/functional/cancelable-callback.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/thread/task-environment.h"

#include <memory>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Exercise the callback owner while move-constructing an invocation argument.
 */
struct MoveObserver {
    /**
     * @brief Construct a repeatable observer of subsequent moves.
     * @param onMove Action invoked when this value is moved.
     */
    explicit MoveObserver(RepeatingCallback<void()> onMove) : on_move_(std::move(onMove)) {
    }

    /**
     * @brief Call the observer during argument forwarding.
     * @param other Value forwarded by the caller.
     */
    MoveObserver(MoveObserver&& other) : on_move_(std::move(other.on_move_)) {
        on_move_.Run();
    }

    /**
     * @brief Callback called by the move constructor.
     */
    RepeatingCallback<void()> on_move_;
};

/**
 * @brief Check delayed handles are skipped after reset, cancellation or owner teardown.
 */
void CheckQueuedGenerations() {
    TaskEnvironment       environment;
    auto&                 loop  = environment.GetRunLoop();
    int                   total = 0;
    CancelableOnceClosure owner;
    CHECK(owner.IsCancelled() && !owner.GetCallback());
    const auto resource = std::make_shared<int>(8);
    owner.Reset(OnceCallback<void()>([resource, &total] { total += *resource; }));
    CHECK(loop.TryPost(owner.GetCallback()));
    CHECK(resource.use_count() == 2);
    owner.Cancel();
    CHECK(resource.use_count() == 1 && owner.IsCancelled() && !owner.GetCallback());

    owner.Reset(OnceCallback<void()>([&total] { total += 30; }));
    CHECK(loop.TryPost(owner.GetCallback()));
    owner.Reset(OnceCallback<void()>([&total] { total += 3; }));
    CHECK(loop.TryPost(owner.GetCallback()) && loop.TryPost(owner.GetCallback()));
    {
        CancelableOnceClosure local(OnceCallback<void()>([&total] { ++total; }));
        CHECK(loop.TryPost(local.GetCallback()));
        // A revoked handle can be discarded away from its owning sequence.
        std::thread release([handle = local.GetCallback()] { CHECK(handle); });
        release.join();
    }
    CHECK(loop.RunUntilIdle() == 5 && total == 3 && owner.IsCancelled());
}

/**
 * @brief Forward references and move-only values with the underlying callback's ownership.
 */
void CheckArgumentsAndReentry() {
    CancelableOnceCallback<void(std::unique_ptr<int>)> once;
    int                                                total = 0;
    once.Reset(OnceCallback<void(std::unique_ptr<int>)>([&](std::unique_ptr<int> value) {
        CHECK(once.IsCancelled() && !once.GetCallback());
        total += *value;
        once.Reset(OnceCallback<void(std::unique_ptr<int>)>(
            [&total](std::unique_ptr<int> next) { total += *next; }));
    }));
    auto first = once.GetCallback();
    auto stale = once.GetCallback();
    std::move(first).Run(std::make_unique<int>(23));
    std::move(stale).Run(std::make_unique<int>(99));
    std::move(once.GetCallback()).Run(std::make_unique<int>(7));
    CHECK(total == 30 && once.IsCancelled());

    CancelableRepeatingCallback<void(int&)> repeating;
    repeating.Reset(
        RepeatingCallback<void(int&)>([&, increment = std::make_unique<int>(4)](int& value) {
            repeating.Cancel();
            value += *increment;
        }));
    const auto handle = repeating.GetCallback();
    const auto copy   = handle;
    handle.Run(total);
    copy.Run(total);
    CHECK(total == 34 && repeating.IsCancelled() && !repeating.GetCallback());
}

/**
 * @brief Ensure a reentrant argument move cannot consume or replace an in-flight target.
 */
void CheckReentrantArgumentMove() {
    CancelableOnceCallback<void(MoveObserver)> owner;
    int                                        calls = 0;
    owner.Reset(OnceCallback<void(MoveObserver)>([&](MoveObserver&&) { ++calls; }));
    auto handle = owner.GetCallback();
    // Prvalue construction avoids a move until the wrapper forwards its argument.
    std::move(handle).Run(MoveObserver(RepeatingCallback<void()>([&] {
        CHECK(owner.IsCancelled());
        owner.Reset(OnceCallback<void(MoveObserver)>([&](MoveObserver&&) { calls += 10; }));
    })));
    CHECK(calls == 1 && !owner.IsCancelled());
    std::move(owner.GetCallback()).Run(MoveObserver(RepeatingCallback<void()>([] {})));
    CHECK(calls == 11 && owner.IsCancelled());
}

}  // namespace

/**
 * @brief Run sequence-affine cancellation and ownership regressions.
 */
void TestCancelableCallback() {
    CheckQueuedGenerations();
    CheckArgumentsAndReentry();
    CheckReentrantArgumentMove();
}

}  // namespace XOS::Common::Tests
