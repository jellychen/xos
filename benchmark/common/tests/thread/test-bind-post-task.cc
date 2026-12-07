/**
 * @file test-bind-post-task.cc
 * @brief Tests typed callback delivery, sequence affinity and queue rejection.
 */

#include "../../../../common/thread/bind-post-task.h"
#include "../../../../common/thread/run-loop.h"
#include "../../../../common/thread/task-runner.h"
#include "../../../../common/thread/waitable-event.h"
#include "../../../../common/diagnostics/check.h"

#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;
using Task = OnceCallback<void()>;

/**
 * @brief Verify asynchronous delivery and argument lifetime on a receiving RunLoop.
 */
void CheckOwnedArguments() {
    RunLoop    loop(4);
    const auto receiver = loop.GetTaskRunner();
    int        outcome  = 0;
    auto       run      = BindPostTask(
        receiver,
        OnceCallback<void(std::unique_ptr<int>, const std::string&)>(
            [&](std::unique_ptr<int> value, const std::string& text) {
                CHECK(receiver.RunsTasksInCurrentSequence() && text == "original");
                outcome = *value;
            }));

    std::thread producer([&, run = std::move(run)]() mutable {
        CHECK(!receiver.RunsTasksInCurrentSequence());
        std::string input = "original";
        std::move(run).Run(std::make_unique<int>(42), input);
        input = "modified after posting";
    });
    producer.join();
    CHECK(outcome == 0 && loop.RunUntilIdle() == 1 && outcome == 42);
}

/**
 * @brief Share a repeating target across producers while dispatching on one pooled sequence.
 */
void CheckRepeatingOnPool() {
    TaskRunner    pool(2, 8);
    const auto    receiver = pool.CreateSequencedTaskRunner();
    WaitableEvent completed(WaitableEvent::ResetMode::MANUAL);
    int           outcome = 0;
    const auto    run     = BindPostTask(
        receiver,
        RepeatingCallback<void(std::unique_ptr<int>)>(
            [&, scale = std::make_unique<int>(2)](std::unique_ptr<int> value) {
                CHECK(receiver.RunsTasksInCurrentSequence());
                outcome += *value * *scale;
            }));
    std::thread first([run] { run.Run(std::make_unique<int>(3)); });
    std::thread second([run] { run.Run(std::make_unique<int>(5)); });
    first.join();
    second.join();
    CHECK(receiver.TryPost(Task([&] { completed.Signal(); })));
    CHECK(completed.WaitUntil(Deadline::After(5s)) && outcome == 16);
}

/**
 * @brief Drop uninvoked adapters away from their destination and drain cleanup on it.
 */
void CheckCleanupOnDestination() {
    RunLoop    loop(4);
    const auto receiver    = loop.GetTaskRunner();
    int        released    = 0;
    auto       makeCapture = [&] {
        return std::shared_ptr<void>(nullptr, [&](void*) noexcept {
            CHECK(receiver.RunsTasksInCurrentSequence());
            ++released;
        });
    };
    auto once      = BindPostTask(receiver, Task([capture = makeCapture()] {
                                 static_cast<void>(capture);
                                 CHECK(false);
                             }));
    auto repeating = BindPostTask(receiver, RepeatingCallback<void()>([capture = makeCapture()] {
                                      static_cast<void>(capture);
                                      CHECK(false);
                                  }));

    std::thread drop([once = std::move(once), repeating = std::move(repeating)] {
        CHECK(once && repeating);
    });
    drop.join();
    CHECK(released == 0 && loop.RunUntilIdle() == 2 && released == 2);
}

/**
 * @brief Drop rejected work without retaining the loop or losing a directly submitted task.
 */
void CheckFullAndExpiredQueues() {
    SequencedTaskRunner receiver;
    bool                accepted = false;
    bool                released = false;
    auto capture = std::shared_ptr<void>(nullptr, [&](void*) noexcept { released = true; });
    const std::weak_ptr<void> weakCapture = capture;
    OnceCallback<void()>      late;
    {
        RunLoop loop(1);
        receiver = loop.GetTaskRunner();
        CHECK(receiver.TryPost(Task([&] { accepted = true; })));
        auto rejected = BindPostTask(receiver, Task([held = std::move(capture)] {
                                         static_cast<void>(held);
                                         CHECK(false);
                                     }));
        std::move(rejected).Run();
        CHECK(released && weakCapture.expired() && !accepted);
        CHECK(loop.RunUntilIdle() == 1 && accepted);
        late = BindPostTask(receiver, Task([] { CHECK(false); }));
    }
    Task rejected([] { CHECK(false); });
    CHECK(!receiver.RunsTasksInCurrentSequence());
    CHECK(!receiver.TryPost(std::move(rejected)) && rejected);
    std::move(late).Run();
}

}  // namespace

/**
 * @brief Run cross-sequence callback routing and cleanup regressions.
 */
void TestBindPostTask() {
    CheckOwnedArguments();
    CheckRepeatingOnPool();
    CheckCleanupOnDestination();
    CheckFullAndExpiredQueues();
}

}  // namespace XOS::Common::Tests
