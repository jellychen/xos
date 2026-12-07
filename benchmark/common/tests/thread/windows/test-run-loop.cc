/**
 * @file test-run-loop.cc
 * @brief Exercises native Win32 message dispatch, wakeups, delays and shutdown.
 */

#include "../../../../../common/thread/backend/windows/run-loop.h"
#include "../../../../../common/thread/event-looper.h"
#include "../../../../../common/timer/timer.h"
#include "../detail/test-native-task-runner.h"
#include "../../../../../common/thread/post-task-and-reply.h"
#include "../../../../../common/diagnostics/check.h"
#include "../../../../../common/functional/scope-exit.h"

#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;
using Mode = WaitableEvent::ResetMode;
using Task = WindowsRunLoop::Task;

/**
 * @brief Drive the normal unfiltered Win32 pump until a test's completion condition.
 * @tparam Predicate Callable returning true once the owner observes completion.
 * @param done Completion check made on the owner thread.
 * @param sleeping Optional producer gate signaled before the first native wait.
 * @return True if complete within the test's steady-clock budget.
 */
template <class Predicate>
bool PumpUntil(Predicate done, WaitableEvent* sleeping = nullptr) {
    const auto limit = Deadline::After(5s);
    while (!done()) {
        if (limit.IsExpired()) {
            return false;
        }
        MSG message{};
        if (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            CHECK(message.message != WM_QUIT);
            TranslateMessage(&message);
            DispatchMessageW(&message);
            continue;
        }
        if (sleeping) {
            sleeping->Signal();
            sleeping = nullptr;
        }
        const auto milliseconds = std::chrono::ceil<std::chrono::milliseconds>(limit.Remaining());
        const auto result       = MsgWaitForMultipleObjectsEx(
            0, nullptr, static_cast<DWORD>(milliseconds.count()), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        CHECK(result == WAIT_OBJECT_0 || result == WAIT_TIMEOUT);
    }
    return true;
}

/**
 * @brief Wake the idle pump for earlier work, honor its deadline and survive an exception.
 */
void CheckNativeScheduling() {
    WindowsRunLoop loop(4);
    const auto     runner = loop.GetTaskRunner();
    WaitableEvent  sleeping(Mode::MANUAL);
    const auto     canceled =
        loop.TryPostCancelableAt(Task([] { CHECK(false); }), Deadline::After(30s).GetTimePoint());
    CHECK(canceled && canceled.IsPending());
    bool delivered = false;

    std::thread producer([&] {
        CHECK(sleeping.WaitUntil(Deadline::After(4s)) && !runner.RunsTasksInCurrentSequence());
        std::this_thread::sleep_for(10ms);
        CHECK(canceled.Cancel() && !canceled.IsPending());
        CHECK(runner.TryPost(Task([] { throw std::runtime_error("native callback"); })));
        const auto due = Deadline::After(20ms);
        CHECK(runner.TryPostAt(
            Task([&, due] {
                CHECK(loop.IsOnOwningThread() && due.IsExpired());
                delivered = true;
            }),
            due.GetTimePoint()));
    });
    CHECK(PumpUntil([&] { return delivered; }, &sleeping));
    producer.join();
}

/**
 * @brief Wake a sleeping native host from a pre-reserved auto-reset event callback.
 */
void CheckNativeWaitableEvent() {
    WindowsRunLoop       loop(1);
    const auto           runner = loop.GetTaskRunner();
    WaitableEvent        sleeping(Mode::MANUAL);
    WaitableEvent        event(Mode::AUTOMATIC);
    WaitableEventWatcher watcher;
    bool                 delivered = false;
    CHECK(watcher.StartWatching(
        event,
        WaitableEventWatcher::EventCallback([&](WaitableEvent* source) {
            CHECK(source == &event && runner.RunsTasksInCurrentSequence());
            delivered = true;
        }),
        runner));

    std::thread producer([&] {
        CHECK(sleeping.WaitUntil(Deadline::After(4s)));
        std::this_thread::sleep_for(10ms);
        event.Signal();
    });
    CHECK(PumpUntil([&] { return delivered; }, &sleeping));
    producer.join();
    CHECK(!event.IsSignaled());
}

/**
 * @brief Publish a move-only result after the origin has entered its native wait.
 */
void CheckNativeReply() {
    WindowsRunLoop loop(1);
    TaskRunner     worker(1, 1);
    const auto     runner = loop.GetTaskRunner();
    WaitableEvent  sleeping(Mode::MANUAL);
    int            received = 0;
    CHECK(PostTaskAndReplyWithResult(
        worker,
        runner,
        OnceCallback<std::unique_ptr<int>()>([&] {
            CHECK(sleeping.WaitUntil(Deadline::After(4s)));
            std::this_thread::sleep_for(10ms);
            return std::make_unique<int>(41);
        }),
        OnceCallback<void(std::unique_ptr<int>)>([&](std::unique_ptr<int> value) {
            CHECK(runner.RunsTasksInCurrentSequence());
            received = *value;
        })));
    CHECK(PumpUntil([&] { return received == 41; }, &sleeping));
}

/**
 * @brief Defer queued work while a callback spins a nested Win32 message loop.
 */
void CheckNestedLoop() {
    WindowsRunLoop loop(2);
    int            executed = 0;
    CHECK(loop.TryPost(Task([&] {
        CHECK(++executed == 1);
        CHECK(loop.TryPost(Task([&] { CHECK(++executed == 2); })));

        // Drive a host-owned timer inside the nested loop to prove it remains responsive.
        const auto timer = SetTimer(nullptr, 0, USER_TIMER_MINIMUM, nullptr);
        CHECK(timer != 0);
        const ScopeExit disarm([timer]() noexcept { KillTimer(nullptr, timer); });
        CHECK(PumpUntil([timer] {
            MSG message{};
            return PeekMessageW(&message, nullptr, WM_TIMER, WM_TIMER, PM_REMOVE) &&
                   message.hwnd == nullptr && message.wParam == timer;
        }));
        CHECK(executed == 1);
    })));
    CHECK(PumpUntil([&] { return executed == 2; }));
}

/**
 * @brief Yield between batches and drain only ready work after a soft shutdown.
 */
void CheckBatchAndShutdown() {
    constexpr int  kTasks = 160;
    WindowsRunLoop loop(kTasks + 1);
    int            executed = 0;
    for (int index = 0; index < kTasks; ++index) {
        CHECK(loop.TryPost(Task([&] { ++executed; })));
    }
    const auto future =
        loop.TryPostCancelableAt(Task([] { CHECK(false); }), Deadline::TimePoint::max());
    CHECK(future.IsPending());
    CHECK(PumpUntil([&] { return executed != 0; }) && executed < kTasks);

    loop.QuitWhenIdle();
    Task rejected([] {});
    CHECK(!loop.GetTaskRunner().TryPost(std::move(rejected)) && rejected);
    CHECK(!future.IsPending());
    CHECK(PumpUntil([&] { return executed == kTasks; }));
}

/**
 * @brief Keep an accepted task when the posted-message quota is temporarily exhausted.
 */
void CheckNativeQueueSaturation() {
    WindowsRunLoop        loop(1);
    constexpr UINT        kFiller    = WM_APP + 57;
    constexpr std::size_t kFillLimit = 20000;
    std::size_t           inserted   = 0;
    // The limit is configurable. Exercise the real failure when it fits in this test budget.
    while (inserted < kFillLimit) {
        if (!PostThreadMessageW(GetCurrentThreadId(), kFiller, 0, 0)) {
            CHECK(GetLastError() == ERROR_NOT_ENOUGH_QUOTA);
            break;
        }
        ++inserted;
    }

    bool delivered = false;
    CHECK(loop.TryPost(Task([&] { delivered = true; })));
    MSG message{};
    for (std::size_t index = 0; index < inserted; ++index) {
        CHECK(PeekMessageW(&message, nullptr, kFiller, kFiller, PM_REMOVE));
        CHECK(message.message == kFiller);
    }
    // No subsequent Common post can cover up a failed native notification.
    CHECK(PumpUntil([&] { return delivered; }));
}

/**
 * @brief Deliver a cross-thread task and timer through the Win32 host's hidden window.
 */
void CheckEventLooperHostTimer() {
    auto created = EventLooper::Create(EventLooper::Mode::HOST);
    CHECK(created);
    auto&       loop   = *created.GetValue();
    const auto  runner = EventLooper::CurrentTaskRunner();
    bool        fired  = false;
    std::thread producer([&] {
        CHECK(EventLooper::Current() == nullptr && Timer::Current() == nullptr);
        CHECK(runner.TryPost(Task([&] {
            CHECK(runner.RunsTasksInCurrentSequence() && EventLooper::Current() == &loop);
            CHECK(Timer::Current()->SetTimeout(
                [&] {
                    CHECK(runner.RunsTasksInCurrentSequence());
                    fired = true;
                },
                5));
        })));
    });
    CHECK(PumpUntil([&] { return fired; }));
    producer.join();
}

}  // namespace

/**
 * @brief Run Common tasks through a real Win32-compatible native message queue.
 */
void TestWindowsRunLoop() {
    CheckNativeScheduling();
    CheckNativeWaitableEvent();
    CheckNativeReply();
    CheckNestedLoop();
    CheckBatchAndShutdown();
    CheckNativeQueueSaturation();
    CheckNativeTaskRunnerLifetime(std::make_unique<WindowsRunLoop>(2));
    CheckEventLooperHostTimer();
}

}  // namespace XOS::Common::Tests
