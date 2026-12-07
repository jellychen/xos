/**
 * @file test-waitable-event-watcher.cc
 * @brief Tests signal consumption, asynchronous dispatch and watch lifetime.
 */

#include "../../../../common/thread/waitable-event-watcher.h"
#include "../../../../common/thread/run-loop.h"
#include "../../../../common/thread/task-runner.h"
#include "../../../../common/diagnostics/check.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;
using Mode     = WaitableEvent::ResetMode;
using Callback = WaitableEventWatcher::EventCallback;
using Task     = SequencedTaskRunner::Task;

/**
 * @brief Deliver a manual event to multiple watchers and allow a callback to rearm.
 */
void CheckManualAndRearm() {
    RunLoop              loop(2);
    const auto           runner = loop.GetTaskRunner();
    WaitableEvent        event(Mode::MANUAL);
    WaitableEventWatcher first;
    WaitableEventWatcher second;
    int                  calls = 0;

    CHECK(first.StartWatching(
        event,
        Callback([&](WaitableEvent* delivered) {
            CHECK(delivered == &event && runner.RunsTasksInCurrentSequence());
            CHECK(!event.IsSignaled());
            ++calls;
            event.Signal();
            CHECK(first.StartWatching(
                event,
                Callback([&](WaitableEvent* next) {
                    CHECK(next == &event && event.IsSignaled());
                    ++calls;
                }),
                runner));
        }),
        runner));
    CHECK(second.StartWatching(event, Callback([&](WaitableEvent*) { ++calls; }), runner));
    event.Signal();
    event.Reset();
    CHECK(calls == 0);
    CHECK(loop.RunUntilIdle() == 3 && calls == 3 && event.IsSignaled());
}

/**
 * @brief Verify automatic signals are accepted by one watcher per call to Signal().
 */
void CheckAutomaticSignals() {
    RunLoop              loop(2);
    const auto           runner = loop.GetTaskRunner();
    WaitableEvent        event(Mode::AUTOMATIC, true);
    WaitableEventWatcher first;
    WaitableEventWatcher second;
    int                  calls = 0;

    CHECK(first.StartWatching(event, Callback([&](WaitableEvent*) { calls |= 1; }), runner));
    CHECK(second.StartWatching(event, Callback([&](WaitableEvent*) { calls |= 2; }), runner));
    CHECK(calls == 0 && !event.IsSignaled());
    CHECK(loop.RunUntilIdle() == 1 && calls == 1);
    std::thread signal([&] { event.Signal(); });
    signal.join();
    CHECK(!event.IsSignaled());
    CHECK(loop.RunUntilIdle() == 1 && calls == 3);
}

/**
 * @brief Release reservations on stop before and after delivery without invoking callbacks.
 */
void CheckCancellationAndCapacity() {
    RunLoop              loop(1);
    const auto           runner = loop.GetTaskRunner();
    WaitableEvent        event(Mode::AUTOMATIC, true);
    WaitableEventWatcher watcher;

    CHECK(loop.TryPost(Task([] {})));
    const auto full = watcher.StartWatching(event, Callback([](WaitableEvent*) {}), runner);
    CHECK(!full && full.GetError() == std::errc::no_buffer_space);
    CHECK(loop.RunUntilIdle() == 1 && event.IsSignaled());

    for (const bool signal : {false, true}) {
        // Capture destruction reenters the event and verifies that the queue slot is free.
        int        captured = 0;
        const auto release  = [&](int* count) noexcept {
            ++*count;
            event.Signal();
            CHECK(loop.TryPost(Task([] {})));
        };
        CHECK(watcher.StartWatching(
            event,
            Callback([probe = std::unique_ptr<int, decltype(release)>(&captured, release)](
                         WaitableEvent*) {
                static_cast<void>(probe);
                CHECK(false);
            }),
            runner));
        const auto busy = watcher.StartWatching(event, Callback([](WaitableEvent*) {}), runner);
        CHECK(!busy && busy.GetError() == std::errc::operation_in_progress);
        CHECK(!loop.TryPost(Task([] {})) && captured == 0);
        if (signal) {
            event.Signal();
            CHECK(!event.IsSignaled());
        }
        watcher.StopWatching();
        CHECK(captured == 1 && event.IsSignaled());
        CHECK(loop.RunUntilIdle() == 1);
    }
}

/**
 * @brief Preserve posted delivery when the event is destroyed and discard it with the watcher.
 */
void CheckEventAndWatcherLifetime() {
    RunLoop              loop(1);
    const auto           runner = loop.GetTaskRunner();
    WaitableEventWatcher watcher;
    auto                 event    = std::make_unique<WaitableEvent>(Mode::AUTOMATIC);
    const auto           expected = reinterpret_cast<std::uintptr_t>(event.get());
    CHECK(watcher.StartWatching(
        *event,
        Callback([&](WaitableEvent* delivered) {
            CHECK(reinterpret_cast<std::uintptr_t>(delivered) == expected);
        }),
        runner));
    event->Signal();
    event.reset();
    CHECK(loop.RunUntilIdle() == 1);

    event         = std::make_unique<WaitableEvent>(Mode::AUTOMATIC);
    auto canceled = std::make_unique<WaitableEventWatcher>();
    CHECK(canceled->StartWatching(
        *event, Callback([](WaitableEvent*) { CHECK(false); }), runner));
    event->Signal();
    canceled.reset();
    CHECK(loop.RunUntilIdle() == 0);

    // Deleting an unsignaled event can race cancellation on the receiving sequence.
    for (int attempt = 0; attempt < 16; ++attempt) {
        event = std::make_unique<WaitableEvent>(Mode::AUTOMATIC);
        CHECK(watcher.StartWatching(
            *event, Callback([](WaitableEvent*) { CHECK(false); }), runner));
        std::thread destroy([event = std::move(event)]() mutable { event.reset(); });
        watcher.StopWatching();
        destroy.join();
    }
    CHECK(loop.RunUntilIdle() == 0);
}

/**
 * @brief Race stop with a signal and verify cancellation does not affect the next generation.
 */
void CheckSignalStopRace() {
    RunLoop              loop(1);
    const auto           runner = loop.GetTaskRunner();
    WaitableEvent        event(Mode::AUTOMATIC);
    WaitableEventWatcher watcher;
    for (int attempt = 0; attempt < 16; ++attempt) {
        CHECK(watcher.StartWatching(
            event, Callback([](WaitableEvent*) { CHECK(false); }), runner));
        std::thread signal([&] { event.Signal(); });
        watcher.StopWatching();
        signal.join();
        CHECK(loop.RunUntilIdle() == 0);
        event.Reset();
    }

    CHECK(watcher.StartWatching(event, Callback([](WaitableEvent*) {}), runner));
    event.Signal();
    CHECK(loop.RunUntilIdle() == 1);
}

/**
 * @brief Publish into a bounded worker sequence in signal order and obey sequence affinity.
 */
void CheckPooledDelivery() {
    WaitableEvent        entered(Mode::MANUAL);
    WaitableEvent        release(Mode::MANUAL);
    WaitableEvent        delivered(Mode::MANUAL);
    WaitableEvent        event(Mode::AUTOMATIC);
    WaitableEventWatcher watcher;
    TaskRunner           pool(2, 2);
    const auto           sequence = pool.CreateSequencedTaskRunner();
    int                  step     = 0;

    const auto wrong = watcher.StartWatching(event, Callback([](WaitableEvent*) {}), sequence);
    CHECK(!wrong && wrong.GetError() == std::errc::operation_not_permitted);
    CHECK(sequence.TryPost(Task([&] {
        CHECK(watcher.StartWatching(
            event,
            Callback([&](WaitableEvent* source) {
                CHECK(source == &event && sequence.RunsTasksInCurrentSequence());
                CHECK(++step == 2);
                watcher.StopWatching();
                delivered.Signal();
            }),
            sequence));
        entered.Signal();
        CHECK(release.WaitUntil(Deadline::After(5s)));
    })));
    CHECK(entered.WaitUntil(Deadline::After(5s)));
    CHECK(sequence.TryPost(Task([&] { CHECK(++step == 1); })));
    CHECK(!sequence.TryPost(Task([] {})));
    event.Signal();
    CHECK(!event.IsSignaled() && !delivered.IsSignaled());
    release.Signal();
    CHECK(delivered.WaitUntil(Deadline::After(5s)));
    CHECK(pool.Shutdown());
}

/**
 * @brief Ensure closing either kind of destination keeps a later automatic signal available.
 */
void CheckDestinationShutdown() {
    WaitableEvent        event(Mode::AUTOMATIC);
    WaitableEventWatcher watcher;
    {
        RunLoop    loop(1);
        const auto runner = loop.GetTaskRunner();
        CHECK(watcher.StartWatching(
            event, Callback([](WaitableEvent*) { CHECK(false); }), runner));
    }
    event.Signal();
    CHECK(event.IsSignaled());

    WaitableEvent armed(Mode::MANUAL);
    {
        TaskRunner pool(1, 1);
        const auto sequence = pool.CreateSequencedTaskRunner();
        CHECK(sequence.TryPost(Task([&] {
            CHECK(watcher.StartWatching(
                event, Callback([](WaitableEvent*) { CHECK(false); }), sequence));
            armed.Signal();
        })));
        CHECK(armed.WaitUntil(Deadline::After(5s)));
        CHECK(pool.Shutdown());
    }
    event.Signal();
    CHECK(event.IsSignaled());
}

}  // namespace

/**
 * @brief Exercise event watchers on owner-thread loops and worker sequences.
 */
void TestWaitableEventWatcher() {
    CheckManualAndRearm();
    CheckAutomaticSignals();
    CheckCancellationAndCapacity();
    CheckEventAndWatcherLifetime();
    CheckSignalStopRace();
    CheckPooledDelivery();
    CheckDestinationShutdown();
}

}  // namespace XOS::Common::Tests
