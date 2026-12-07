/**
 * @file test-run-loop.cc
 * @brief Covers owner-thread dispatch, scheduling and shutdown.
 */

#include "../../../../common/thread/run-loop.h"
#include "../../../../common/thread/waitable-event.h"
#include "../../../../common/diagnostics/check.h"

#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Verify asynchronous posting wakes a waiting loop and runs work on the owner.
 */
void CheckCrossThreadPosting() {
    RunLoop       loop(4);
    WaitableEvent complete(WaitableEvent::ResetMode::MANUAL);
    const auto    owner      = std::this_thread::get_id();
    const auto    due        = Deadline::After(5ms).GetTimePoint();
    unsigned int  dispatched = 0;

    // The producer remains available to close the loop if timed work does not wake the owner.
    std::thread producer([&] {
        CHECK(!loop.IsOnOwningThread());
        CHECK(loop.TryPostAt(
            RunLoop::Task([&] {
                CHECK(loop.IsOnOwningThread() && std::this_thread::get_id() == owner);
                CHECK(Deadline::Clock::now() >= due);
                ++dispatched;
                loop.QuitWhenIdle();
                complete.Signal();
            }),
            due));
        if (!complete.WaitUntil(Deadline::After(5s))) {
            loop.Quit();
        }
    });
    loop.Run();
    producer.join();
    CHECK(dispatched == 1);
}

/**
 * @brief Verify orderly quit, immediate quit and destruction outside the queue lock.
 */
void CheckShutdown() {
    RunLoop                  loop(5);
    auto                     capture = std::make_shared<int>(1);
    const std::weak_ptr<int> held    = capture;
    CHECK(loop.TryPostAt(
        RunLoop::Task([keep = std::move(capture)] { CHECK(!keep); }),
        Deadline::TimePoint::max()));
    CHECK(loop.RunUntilIdle() == 0);

    // Closing for drain disposes of future work but retains both ready callbacks.
    unsigned int ready = 0;
    CHECK(loop.TryPost(RunLoop::Task([&] { ++ready; })));
    CHECK(loop.TryPost(RunLoop::Task([&] { ++ready; })));
    loop.QuitWhenIdle();
    CHECK(held.expired());
    loop.Run();
    CHECK(ready == 2);
    RunLoop::Task rejected([] { CHECK(false); });
    CHECK(!loop.TryPost(std::move(rejected)) && rejected);

    // An immediate quit can escalate an earlier request to drain. The discarded capture's
    // deleter posts back to the closed queue, so cancellation must occur outside its lock.
    RunLoop              discard(1);
    bool                 destroyed = false;
    std::shared_ptr<int> reentrant(new int(5), [&](int* value) noexcept {
        delete value;
        destroyed = true;
        RunLoop::Task retry([] { CHECK(false); });
        CHECK(!discard.TryPost(std::move(retry)) && retry);
    });
    CHECK(discard.TryPost(RunLoop::Task([keep = std::move(reentrant)] { CHECK(!keep); })));
    discard.QuitWhenIdle();
    CHECK(!destroyed);
    discard.Quit();
    CHECK(destroyed && discard.RunUntilIdle() == 0);
}

/**
 * @brief Verify that an exception returns control and leaves the loop driveable.
 */
void CheckExceptionRecovery() {
    RunLoop loop(2);
    CHECK(loop.TryPost(RunLoop::Task([] { throw std::runtime_error("loop callback"); })));
    try {
        loop.Run();
        CHECK(false);
    } catch (const std::runtime_error&) {
        // A later drive can run newly posted work after the exception crosses the owner boundary.
        bool ran = false;
        CHECK(loop.TryPost(RunLoop::Task([&] {
            ran = true;
            loop.Quit();
        })));
        CHECK(loop.RunUntilIdle() == 1 && ran);
    }
}

}  // namespace

/**
 * @brief Run current-thread loop regressions.
 */
void TestRunLoop() {
    CheckCrossThreadPosting();
    CheckShutdown();
    CheckExceptionRecovery();
}

}  // namespace XOS::Common::Tests
