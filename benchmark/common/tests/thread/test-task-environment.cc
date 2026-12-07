/**
 * @file test-task-environment.cc
 * @brief Validates monotonic mock time, queue semantics and deterministic delayed dispatch.
 */

#include "../../../../common/thread/task-environment.h"
#include "../../../../common/diagnostics/check.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;
using Task      = RunLoop::Task;
using TimePoint = Deadline::TimePoint;

/**
 * @brief Assert a successful drive completed exactly the expected callbacks.
 * @param result Drive result to inspect.
 * @param completed Expected callback count.
 */
void CheckCount(const Result<std::size_t, std::errc>& result, std::size_t completed) {
    CHECK(result && result.GetValue() == completed);
}

/**
 * @brief Observe scheduling instants and interleave nested immediate and delayed posts.
 */
void CheckStepwiseAdvance() {
    const TimePoint                          start{3s};
    TaskEnvironment                          environment(6, start);
    TaskEnvironment                          independent(1, start);
    auto&                                    loop = environment.GetRunLoop();
    std::array<std::pair<int, TimePoint>, 4> observed{};
    std::size_t                              count = 0;
    const auto record         = [&](int value) { observed.at(count++) = {value, loop.NowTicks()}; };
    bool       independentRan = false;
    CHECK(independent.GetRunLoop().TryPostDelayed(Task([&] { independentRan = true; }), 10ms));

    const auto canceled = loop.TryPostCancelableDelayed(Task([] { CHECK(false); }), 1ms);
    CHECK(canceled && environment.NextTaskTime() == start + 1ms);
    CHECK(loop.TryPostDelayed(
        Task([&] {
            record(1);
            CHECK(loop.TryPost(Task([&] { record(3); })));
            CHECK(loop.TryPostDelayed(Task([&] { record(4); }), 5ms));
        }),
        10ms));
    CHECK(loop.TryPostAt(Task([&] { record(2); }), start + 10ms));
    CHECK(canceled.Cancel() && !canceled.IsPending());
    CHECK(environment.NextTaskTime() == start + 10ms);

    CheckCount(environment.RunUntilIdle(), 0);
    CHECK(environment.NowTicks() == start);
    CheckCount(environment.FastForwardBy(20ms), observed.size());
    const std::array expected{
        std::pair{1, start + 10ms},
        std::pair{2, start + 10ms},
        std::pair{3, start + 10ms},
        std::pair{4, start + 15ms},
    };
    CHECK(observed == expected && !environment.NextTaskTime());
    CHECK(environment.NowTicks() == start + 20ms);
    CHECK(independent.NowTicks() == start && !independentRan);
    CheckCount(independent.FastForwardBy(10ms), 1);
    CHECK(independentRan && independent.NowTicks() == start + 10ms);
}

/**
 * @brief Jump the clock without dispatching and use the existing loop to drain ready work.
 */
void CheckAdvanceWithoutDispatch() {
    const TimePoint start{};
    TaskEnvironment environment;
    auto&           loop = environment.GetRunLoop();
    int             step = 0;
    CHECK(loop.TryPostDelayed(
        Task([&] {
            CHECK(++step == 1 && environment.NowTicks() == start + 1h);
            CHECK(loop.TryPostDelayed(
                Task([&] { CHECK(++step == 3 && loop.NowTicks() == start + 1h + 2ms); }), 2ms));
        }),
        10ms));
    CHECK(loop.TryPostDelayed(
        Task([&] { CHECK(++step == 2 && loop.NowTicks() == start + 1h); }), 30ms));

    CHECK(environment.AdvanceClock(1h) && step == 0);
    CHECK(environment.NextTaskTime() == start + 10ms);
    CHECK(loop.RunUntilIdle() == 2 && step == 2);
    CHECK(environment.NowTicks() == start + 1h);
    CheckCount(environment.FastForwardUntilNoTasksRemain(), 1);
    CHECK(step == 3 && environment.NowTicks() == start + 1h + 2ms);
    CheckCount(environment.FastForwardUntilNoTasksRemain(0), 0);
    CHECK(environment.NowTicks() == start + 1h + 2ms);
}

/**
 * @brief Verify budget exhaustion preserves the next task and the current clock value.
 */
void CheckBudgetAndCapacity() {
    const TimePoint start{};
    TaskEnvironment environment(2);
    auto&           loop       = environment.GetRunLoop();
    std::size_t     executions = 0;
    CHECK(loop.TryPostDelayed(Task([&] { ++executions; }), 10ms));
    const auto ticket = loop.TryPostCancelableDelayed(Task([&] { ++executions; }), 20ms);
    Task       retry([&] { ++executions; });
    CHECK(ticket && !loop.TryPostDelayed(std::move(retry), -1ms) && retry);

    const auto probe = environment.FastForwardBy(1h, 0);
    CHECK(!probe && probe.GetError() == std::errc::resource_unavailable_try_again);
    CHECK(executions == 0 && environment.NowTicks() == start);
    const auto limited = environment.FastForwardUntilNoTasksRemain(1);
    CHECK(!limited && limited.GetError() == std::errc::resource_unavailable_try_again);
    CHECK(executions == 1 && environment.NowTicks() == start + 10ms);
    CHECK(ticket.IsPending() && ticket.Cancel());
    CHECK(loop.TryPostDelayed(std::move(retry), -1ms) && !retry);
    CheckCount(environment.RunUntilIdle(1), 1);
    CHECK(executions == 2 && environment.NowTicks() == start + 10ms);
}

/**
 * @brief Preserve ready work and cancel future work when another thread closes a virtual loop.
 */
void CheckVirtualQuitCutoff() {
    const auto      start = TimePoint::max() - 100ms;
    TaskEnvironment environment(3, start);
    auto&           loop   = environment.GetRunLoop();
    int             step   = 0;
    const auto      ready  = loop.TryPostCancelableDelayed(Task([&] { ++step; }), 10ms);
    const auto      future = loop.TryPostCancelableDelayed(Task([] { CHECK(false); }), 20ms);
    CHECK(ready.IsPending() && future.IsPending());
    CHECK(environment.AdvanceClock(10ms));

    std::thread closer([&] { loop.QuitWhenIdle(); });
    closer.join();
    CHECK(ready.IsPending() && !future.IsPending() && !future.Cancel());
    CHECK(environment.NextTaskTime() == start + 10ms);
    CheckCount(environment.FastForwardBy(100ms), 1);
    CHECK(step == 1 && environment.NowTicks() == TimePoint::max());
    Task rejected([] { CHECK(false); });
    CHECK(!loop.TryPostDelayed(std::move(rejected), 0ms) && rejected);
}

/**
 * @brief Keep virtual updates on the owner thread and prevent recursive dispatch.
 */
void CheckOrdinaryRunAndOwnership() {
    TaskEnvironment environment;
    auto&           loop      = environment.GetRunLoop();
    std::size_t     completed = 0;
    std::thread     producer([&] {
        const auto advance = environment.AdvanceClock(1ms);
        const auto drive   = environment.RunUntilIdle();
        CHECK(!advance && advance.GetError() == std::errc::operation_not_permitted);
        CHECK(!drive && drive.GetError() == std::errc::operation_not_permitted);
        CHECK(loop.TryPostDelayed(
            Task([&] {
                CHECK(loop.IsOnOwningThread() && loop.NowTicks() == TimePoint{2ms});
                const auto nested = environment.FastForwardBy(10ms);
                CHECK(!nested && nested.GetError() == std::errc::resource_deadlock_would_occur);
                ++completed;
                CHECK(loop.TryPostDelayed(
                    Task([&] {
                        CHECK(loop.NowTicks() == TimePoint{3ms});
                        ++completed;
                        loop.Quit();
                    }),
                    1ms));
            }),
            2ms));
    });
    producer.join();
    CHECK(environment.NowTicks() == TimePoint{});
    loop.Run();
    CHECK(completed == 2 && environment.NowTicks() == TimePoint{3ms});
}

/**
 * @brief Resume driving after a throwing callback and handle the last representable deadline.
 */
void CheckExceptionRecoveryAndSaturation() {
    const auto      start = TimePoint::max() - 3ms;
    TaskEnvironment environment(2, start);
    auto&           loop            = environment.GetRunLoop();
    const auto      negativeAdvance = environment.AdvanceClock(-1ms);
    const auto      negativeForward = environment.FastForwardBy(-1ms);
    CHECK(!negativeAdvance && negativeAdvance.GetError() == std::errc::invalid_argument);
    CHECK(!negativeForward && negativeForward.GetError() == std::errc::invalid_argument);
    CHECK(loop.TryPostDelayed(Task([] { throw std::runtime_error("test callback"); }), 1ms));
    bool ran = false;
    CHECK(loop.TryPostDelayed(Task([&] { ran = true; }), 1s));
    try {
        static_cast<void>(environment.FastForwardBy(1s));
        CHECK(false);
    } catch (const std::runtime_error&) {
        CHECK(environment.NowTicks() == start + 1ms && !ran);
    }
    CHECK(environment.NextTaskTime() == TimePoint::max());
    CheckCount(environment.FastForwardBy(1s), 1);
    CHECK(ran && environment.NowTicks() == TimePoint::max());
}

}  // namespace

/**
 * @brief Run deterministic scheduling and virtual clock regressions.
 */
void TestTaskEnvironment() {
    CheckStepwiseAdvance();
    CheckAdvanceWithoutDispatch();
    CheckBudgetAndCapacity();
    CheckVirtualQuitCutoff();
    CheckOrdinaryRunAndOwnership();
    CheckExceptionRecoveryAndSaturation();
}

}  // namespace XOS::Common::Tests
