/**
 * @file test-event-looper.cc
 * @brief Verifies native event loop lifecycle, owner-thread dispatch and timers.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/thread/event-looper.h"
#include "../../../../common/thread/waitable-event.h"
#include "../../../../common/time/one-shot-timer.h"
#include "../../../../common/time/repeating-timer.h"
#include "../../../../common/timer/timer.h"
#include "event-looper-pressure.h"

#include <chrono>
#include <functional>
#include <thread>

#if defined(COMMON_HAS_WINDOWS_RUN_LOOP)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(COMMON_HAS_POSIX_IO_RUN_LOOP) && !defined(__APPLE__)
#include "../../../../common/functional/scope-exit.h"
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#endif

namespace XOS::Common::Tests {

#if defined(__ANDROID__)
/**
 * @brief Exercise tasks and timers through the Android NDK looper.
 */
void TestAndroidEventLooper();
#endif

namespace {

using namespace std::chrono_literals;
using Task = SequencedTaskRunner::Task;

/**
 * @brief Check the task-only loop's capability boundary and nested-run guard.
 */
void CheckTaskLoopCapabilities() {
    constexpr auto invalidMode = static_cast<EventLooper::Mode>(-1);
    CHECK(!EventLooper::Supports(invalidMode));
    CHECK(EventLooper::Create(invalidMode).GetError() == std::errc::invalid_argument);
    CHECK(!EventLooper::CurrentTaskRunner().TryPost(Task([] { CHECK(false); })));

    auto created = EventLooper::Create(EventLooper::Mode::TASKS);
    CHECK(created);
    auto& loop = *created.GetValue();
    CHECK(loop.GetHostDescriptor() == -1 && !loop.DispatchHostEvents());
    const auto watch = loop.WatchDescriptor(
        -1,
        EventLooper::DescriptorInterest::READ,
        [](int, EventLooper::DescriptorEvents) { CHECK(false); },
        false);
    CHECK(!watch && watch.GetError() == std::errc::operation_not_supported);
    CHECK(loop.UnwatchDescriptor(1).GetError() == std::errc::operation_not_supported);
    CHECK(loop.GetTaskRunner().TryPost(Task([&] {
        CHECK(loop.Run().GetError() == std::errc::operation_in_progress);
        loop.Quit();
    })));
    CHECK(loop.Run().GetValue() == 0);
}

#if defined(COMMON_HAS_WINDOWS_RUN_LOOP)
/**
 * @brief Handle a native WM_TIMER and send a WM_QUIT with a known process exit code.
 * @param timer Identifier used to cancel the repeating Win32 timer.
 */
void CALLBACK HandleNativeTimer(HWND, UINT, UINT_PTR timer, DWORD) {
    CHECK(KillTimer(nullptr, timer) != FALSE);
    PostQuitMessage(41);
}

/**
 * @brief Check that the owned pump dispatches a native timer message and consumes WM_QUIT.
 */
void CheckNativeEvents() {
    auto created = EventLooper::Create();
    CHECK(created);
    auto&        loop = *created.GetValue();
    OneShotTimer timeout(loop);
    CHECK(timeout.Start(3s, Task([] { CHECK(false); })));
    CHECK(SetTimer(nullptr, 0, 1, HandleNativeTimer) != 0);
    const auto exit = loop.Run();
    CHECK(exit && exit.GetValue() == 41 && !timeout.IsRunning());
}
#elif defined(COMMON_HAS_POSIX_IO_RUN_LOOP) && !defined(__APPLE__)
/**
 * @brief Check readiness delivery and one-shot removal for a real nonblocking pipe.
 */
void CheckNativeEvents() {
    int ends[2];
    CHECK(pipe(ends) == 0);
    const ScopeExit closePipe([&]() noexcept {
        close(ends[0]);
        close(ends[1]);
    });
    CHECK(fcntl(ends[0], F_SETFL, O_NONBLOCK) == 0);
    auto created = EventLooper::Create();
    CHECK(created);
    auto&      loop      = *created.GetValue();
    bool       readReady = false;
    const auto watch     = loop.WatchDescriptor(
        ends[0],
        EventLooper::DescriptorInterest::READ,
        [&](int fd, EventLooper::DescriptorEvents events) {
            char byte = '\0';
            CHECK(events.readable_ && read(fd, &byte, 1) == 1 && byte == 'x');
            readReady = true;
            loop.Quit();
        },
        true);
    CHECK(watch);
    const char sample = 'x';
    CHECK(write(ends[1], &sample, 1) == 1);
    OneShotTimer timeout(loop);
    CHECK(timeout.Start(3s, Task([] { CHECK(false); })));
    const auto exit = loop.Run();
    CHECK(exit && exit.GetValue() == 0 && readReady);
    const auto removed = loop.UnwatchDescriptor(watch.GetValue());
    CHECK(!removed && removed.GetError() == std::errc::no_such_file_or_directory);
}
#endif

/**
 * @brief Check monotonic delays, periodic rearming and native wakeup from another thread.
 */
void CheckOwnedLoop(EventLooper::Mode mode) {
    auto created = EventLooper::Create(mode);
    CHECK(created);
    auto& loop = *created.GetValue();
    CHECK(EventLooper::Current() == &loop && Timer::Current());
    const auto runner    = EventLooper::CurrentTaskRunner();
    const auto duplicate = EventLooper::Create(mode);
    CHECK(!duplicate && duplicate.GetError() == std::errc::device_or_resource_busy);
    OneShotTimer   once(loop);
    RepeatingTimer recurring(loop);
    OneShotTimer   timeout(loop);
    WaitableEvent  timersDone(WaitableEvent::ResetMode::MANUAL);
    int            ticks       = 0;
    bool           oneShotDone = false;

    const auto deadline = Deadline::After(10ms);
    CHECK(once.Start(
        10ms, Task([&] {
            CHECK(runner.RunsTasksInCurrentSequence() && deadline.IsExpired() && !once.IsRunning());
            oneShotDone = true;
        })));
    CHECK(recurring.Start(20ms, RepeatingTimer::Callback([&] {
                              CHECK(runner.RunsTasksInCurrentSequence());
                              ++ticks;
                              if (ticks == 2) {
                                  CHECK(oneShotDone);
                                  recurring.Stop();
                                  timersDone.Signal();
                              }
                          })));
    CHECK(timeout.Start(4s, Task([] { CHECK(false); })));

    // The producer shuts down the loop even if the owner is blocked in a native wait.
    std::thread producer([&] {
        CHECK(!runner.RunsTasksInCurrentSequence());
        CHECK(EventLooper::Current() == nullptr && Timer::Current() == nullptr);
        const auto wrongThread = loop.Run();
        CHECK(!wrongThread && wrongThread.GetError() == std::errc::operation_not_permitted);
        CHECK(timersDone.WaitUntil(Deadline::After(3s)));
        loop.Quit();
    });
    const auto  exit = loop.Run();
    producer.join();
    CHECK(exit && exit.GetValue() == 0 && ticks == 2 && !timeout.IsRunning());
    CHECK(!runner.TryPost(Task([] { CHECK(false); })));

    created.GetValue().reset();
    CHECK(EventLooper::Current() == nullptr && Timer::Current() == nullptr);

    // Quit() before the first wait must also be observed.
    auto stopped = EventLooper::Create(mode);
    CHECK(stopped);
    stopped.GetValue()->Quit();
    const auto stoppedExit = stopped.GetValue()->Run();
    CHECK(stoppedExit && stoppedExit.GetValue() == 0);
}

/**
 * @brief Verify thread-local timers run even when the ordinary task queue is full.
 * @param mode Dedicated-task or native owned dispatch.
 */
void CheckCurrentTimer(EventLooper::Mode mode) {
    auto created = EventLooper::Create(mode, 1);
    CHECK(created);
    auto&      loop   = *created.GetValue();
    auto&      timer  = *Timer::Current();
    const auto runner = EventLooper::CurrentTaskRunner();
    CHECK(runner.TryPostAt(Task([] { CHECK(false); }), Deadline::After(3s).GetTimePoint()));
    CHECK(!runner.TryPost(Task([] { CHECK(false); })));
    int           ticks = 0;
    Timer::Handle interval;
    interval = timer.SetInterval(
        Timer::Callback([&] {
            CHECK(EventLooper::Current() == &loop && Timer::Current() == &timer);
            if (++ticks == 2) {
                CHECK(timer.Cancel(interval));
                CHECK(timer.SetTimeout([&] { loop.Quit(); }, 5));
            }
        }),
        5);
    CHECK(interval && timer.SetTimeout([] { CHECK(false); }, 3000));
    const auto exit = loop.Run();
    CHECK(exit && exit.GetValue() == 0 && ticks == 2);
    CHECK(!timer.SetTimeout([] { CHECK(false); }) && timer.Size() == 0);
}

/**
 * @brief Require due timers to run while ready tasks keep posting older deadlines.
 * @param mode Dedicated-task or native owned dispatch.
 */
void CheckOverdueTimerProgress(EventLooper::Mode mode) {
    auto created = EventLooper::Create(mode, 1);
    CHECK(created);
    auto&         loop          = *created.GetValue();
    const auto    runner        = loop.GetTaskRunner();
    constexpr int kFailureLimit = 256;
    int           tasks         = 0;
    int           timers        = 0;

    // Keep one task ready with a deadline earlier than either timer throughout the run.
    std::function<void()> post;
    post = [&] {
        CHECK(runner.TryPostAt(
            Task([&] {
                if (++tasks == kFailureLimit) {
                    loop.Quit();
                } else {
                    post();
                }
            }),
            Deadline::TimePoint::min()));
    };
    post();
    const auto onTimer = [&] {
        CHECK(runner.RunsTasksInCurrentSequence());
        if (++timers == 2) {
            loop.Quit();
        }
    };
    CHECK(Timer::Current()->SetTimeout(onTimer));
    CHECK(Timer::Current()->SetTimeout(onTimer));
    const auto exit = loop.Run();
    CHECK(exit && exit.GetValue() == 0 && timers == 2 && tasks > 0 && tasks <= 64);
}

/**
 * @brief Run the pressure workload on an owned Common or native event pump.
 * @param mode Dedicated-task or native owned dispatch.
 */
void CheckOwnedPressure(EventLooper::Mode mode) {
    auto created = EventLooper::Create(mode, 32);
    CHECK(created);
    auto& loop = *created.GetValue();
    CheckEventLooperPressure(loop, [&](const auto& done) {
        const auto result = loop.Run();
        CHECK(result && result.GetValue() == 0 && done());
    });
}

/**
 * @brief Exercise closure while the owner is in a callback and producers are still posting.
 * @param mode Dedicated task or native dispatch for the owning thread.
 */
void CheckConcurrentQuit(EventLooper::Mode mode) {
    for (int cycle = 0; cycle < 16; ++cycle) {
        auto created = EventLooper::Create(mode, 8);
        CHECK(created);
        auto&         loop   = *created.GetValue();
        auto&         timer  = *Timer::Current();
        const auto    runner = loop.GetTaskRunner();
        WaitableEvent active(WaitableEvent::ResetMode::MANUAL);
        WaitableEvent posted(WaitableEvent::ResetMode::MANUAL);
        WaitableEvent closed(WaitableEvent::ResetMode::MANUAL);
        const auto    deadline = Deadline::After(5s);
        CHECK(timer.SetTimeout([] { CHECK(false); }, 60000));
        CHECK(runner.TryPost(Task([&] {
            active.Signal();
            CHECK(closed.WaitUntil(deadline));
            CHECK(!timer.SetTimeout([] { CHECK(false); }));
        })));
        std::thread producer([&] {
            CHECK(active.WaitUntil(deadline));
            CHECK(runner.TryPost(Task([] { CHECK(false); })));
            posted.Signal();
            for (int attempt = 0; attempt < 128; ++attempt) {
                static_cast<void>(runner.TryPost(Task([] { CHECK(false); })));
            }
        });
        std::thread closer([&] {
            CHECK(posted.WaitUntil(deadline));
            loop.Quit();
            closed.Signal();
        });
        const auto  result = loop.Run();
        producer.join();
        closer.join();
        CHECK(result && result.GetValue() == 0 && timer.Size() == 0);
        CHECK(!runner.TryPost(Task([] { CHECK(false); })));
    }
}

#if defined(COMMON_HAS_POSIX_IO_RUN_LOOP) && defined(__linux__) && !defined(__ANDROID__) && \
    !defined(__OHOS__)
/**
 * @brief Drive a GUI-style outer poll without calling EventLooper::Run().
 */
void CheckLinuxHostedLoop() {
    {
        auto created = EventLooper::Create(EventLooper::Mode::HOST);
        CHECK(created);
        auto&  loop = *created.GetValue();
        pollfd descriptor{loop.GetHostDescriptor(), POLLIN, 0};
        CHECK(descriptor.fd >= 0);
        auto&      timer = *Timer::Current();
        const auto later = timer.SetTimeout([] { CHECK(false); }, 30000);
        CHECK(later);
        // Arm the old deadline then require a producer and timerfd to wake the host separately.
        CHECK(poll(&descriptor, 1, 4000) == 1 && (descriptor.revents & POLLIN));
        CHECK(!loop.DispatchHostEvents());
        const auto  runner = EventLooper::CurrentTaskRunner();
        bool        fired  = false;
        std::thread producer([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            CHECK(runner.TryPost(Task([&] {
                CHECK(Timer::Current()->SetTimeout(
                    [&] {
                        CHECK(timer.Cancel(later));
                        fired = true;
                    },
                    10));
            })));
        });
        CHECK(poll(&descriptor, 1, 4000) == 1 && (descriptor.revents & POLLIN));
        CHECK(loop.DispatchHostEvents() && !fired);
        while (!fired) {
            CHECK(poll(&descriptor, 1, 4000) == 1 && (descriptor.revents & POLLIN));
            loop.DispatchHostEvents();
        }
        producer.join();
        loop.Quit();
        CHECK(loop.GetHostDescriptor() < 0);
    }
    auto created = EventLooper::Create(EventLooper::Mode::HOST, 32);
    CHECK(created);
    auto&  loop = *created.GetValue();
    pollfd descriptor{loop.GetHostDescriptor(), POLLIN, 0};
    CheckEventLooperPressure(loop, [&](const auto& done) {
        while (!done()) {
            CHECK(poll(&descriptor, 1, 5000) == 1 && (descriptor.revents & POLLIN));
            loop.DispatchHostEvents();
        }
    });
}
#endif

}  // namespace

/**
 * @brief Validate the common facade without competing with a test app's existing GUI pump.
 */
void TestEventLooper() {
    CheckTaskLoopCapabilities();
    const auto invalid = EventLooper::Create(EventLooper::Mode::OWNED, 0);
    CHECK(!invalid && invalid.GetError() == std::errc::invalid_argument);

    auto host = EventLooper::Create(EventLooper::Mode::HOST);
#if defined(__OHOS__)
    CHECK(EventLooper::Supports(EventLooper::Mode::HOST));
    CHECK(!host && host.GetError() == std::errc::invalid_argument);
#elif defined(__ANDROID__)
    CHECK(EventLooper::Supports(EventLooper::Mode::HOST));
    if (!host) {
        CHECK(host.GetError() == std::errc::operation_not_supported);
    } else {
        host.GetValue().reset();
    }
#else
    if (EventLooper::Supports(EventLooper::Mode::HOST)) {
        CHECK(host);
#if defined(__APPLE__) || defined(_WIN32)
        CHECK(host.GetValue()->GetHostDescriptor() == -1 && !host.GetValue()->DispatchHostEvents());
#endif
        const auto run = host.GetValue()->Run();
        CHECK(!run && run.GetError() == std::errc::operation_not_supported);
        host.GetValue()->Quit();
        host.GetValue().reset();
    } else {
        CHECK(!host && host.GetError() == std::errc::operation_not_supported);
    }
#endif
    if (!EventLooper::Supports()) {
        const auto owned = EventLooper::Create();
        CHECK(!owned && owned.GetError() == std::errc::operation_not_supported);
    }

    std::thread owner([] {
        CheckOwnedLoop(EventLooper::Mode::TASKS);
        CheckCurrentTimer(EventLooper::Mode::TASKS);
        CheckOverdueTimerProgress(EventLooper::Mode::TASKS);
        CheckOwnedPressure(EventLooper::Mode::TASKS);
        CheckConcurrentQuit(EventLooper::Mode::TASKS);
        if (EventLooper::Supports()) {
            CheckOwnedLoop(EventLooper::Mode::OWNED);
            CheckCurrentTimer(EventLooper::Mode::OWNED);
            CheckOverdueTimerProgress(EventLooper::Mode::OWNED);
            CheckOwnedPressure(EventLooper::Mode::OWNED);
            CheckConcurrentQuit(EventLooper::Mode::OWNED);
#if defined(COMMON_HAS_WINDOWS_RUN_LOOP) || \
    (defined(COMMON_HAS_POSIX_IO_RUN_LOOP) && !defined(__APPLE__))
            CheckNativeEvents();
#endif
        }
#if defined(COMMON_HAS_POSIX_IO_RUN_LOOP) && defined(__linux__) && !defined(__ANDROID__) && \
    !defined(__OHOS__)
        CheckLinuxHostedLoop();
#elif defined(__ANDROID__)
        TestAndroidEventLooper();
#endif
    });
    owner.join();
}

}  // namespace XOS::Common::Tests
