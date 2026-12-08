/**
 * @file test-io-run-loop.cc
 * @brief Exercises descriptor lifetime, task fairness and cross-thread native wakeups.
 */

#include "../../../../../common/thread/backend/posix/io-run-loop.h"
#include "../../../../../common/thread/backend/posix/io-poller.h"
#include "../detail/test-native-task-runner.h"
#include "../../../../../common/diagnostics/check.h"
#include "../../../../../common/functional/scope-exit.h"

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Verify that dispatch rejects stale registrations and keeps active callbacks alive.
 */
void TestRegistrationLifetime() {
    PosixIoRunLoop     loop(4, 2);
    std::array<int, 2> firstPipe{};
    std::array<int, 2> secondPipe{};
    CHECK(pipe(firstPipe.data()) == 0);
    const ScopeExit closeFirstWrite([&]() noexcept { close(firstPipe[1]); });
    CHECK(pipe(secondPipe.data()) == 0);
    const ScopeExit closeSecondRead([&]() noexcept { close(secondPipe[0]); });
    CHECK(close(secondPipe[1]) == 0);

    // A past registration must never dispatch when a callback removes it in the same poll batch.
    PosixIoRunLoop::WatchId firstId   = 0;
    PosixIoRunLoop::WatchId secondId  = 0;
    bool                    markerRan = false;
    auto invalid = loop.Watch(-1, PosixIoRunLoop::Interest::READ, [](int, auto) {});
    CHECK(!invalid && invalid.GetError() == std::errc::bad_file_descriptor);

    const auto first = loop.Watch(
        firstPipe[0], PosixIoRunLoop::Interest::READ, [&](int fd, PosixIoRunLoop::Events ready) {
            CHECK(ready.readable_ && !ready.error_);
            CHECK((fcntl(fd, F_GETFD) & FD_CLOEXEC) != 0);
            char byte = 0;
            CHECK(read(fd, &byte, 1) == 1 && byte == 'a');
            CHECK(loop.Unwatch(firstId));
            CHECK(loop.Unwatch(secondId));
            CHECK(!loop.Unwatch(secondId));

            // The callback's borrowed descriptor remains live through self-removal.
            CHECK(fcntl(fd, F_GETFD) >= 0);
            CHECK(loop.TryPost(PosixIoRunLoop::Task([&, fd] {
                CHECK(fcntl(fd, F_GETFD) == -1 && errno == EBADF);
                markerRan = true;
            })));

            const auto replacement = loop.Watch(
                secondPipe[0],
                PosixIoRunLoop::Interest::READ,
                [&](int watched, PosixIoRunLoop::Events changed) {
                    CHECK(markerRan);
                    CHECK((changed.hangup_ || changed.readable_) && !changed.error_);
                    char byteAtEof;
                    CHECK(read(watched, &byteAtEof, 1) == 0);
                    loop.Quit();
                });
            CHECK(replacement && replacement.GetValue() != secondId);
        });
    CHECK(first);
    firstId = first.GetValue();
    CHECK(close(firstPipe[0]) == 0);

    const auto second =
        loop.Watch(secondPipe[0], PosixIoRunLoop::Interest::READ, [](int, auto) { CHECK(false); });
    CHECK(second);
    secondId                               = second.GetValue();
    PosixIoRunLoop::WatchCallback overflow = [](int, auto) {};
    const auto                    full =
        loop.Watch(firstPipe[1], PosixIoRunLoop::Interest::WRITE, std::move(overflow));
    CHECK(!full && full.GetError() == std::errc::no_buffer_space && overflow);
    CHECK(write(firstPipe[1], "a", 1) == 1);
    CHECK(loop.TryPostAt(PosixIoRunLoop::Task([] { CHECK(false); }), Deadline::Clock::now() + 3s));

    loop.Run();
    CHECK(markerRan);
    CHECK(!loop.Unwatch(firstId));
    const auto closed =
        loop.Watch(firstPipe[1], PosixIoRunLoop::Interest::WRITE, std::move(overflow));
    CHECK(!closed && closed.GetError() == std::errc::operation_canceled && overflow);
}

/**
 * @brief Verify that an I/O watch gets a turn even with queued work and survives a task exception.
 */
void TestFairDispatch() {
    PosixIoRunLoop     loop(100, 1);
    std::array<int, 2> descriptors{};
    CHECK(pipe(descriptors.data()) == 0);
    const ScopeExit closePipe([&]() noexcept {
        close(descriptors[0]);
        close(descriptors[1]);
    });
    bool            observedException = false;
    std::size_t     ran               = 0;
    int             borrowed          = -1;
    const auto      watch             = loop.Watch(
        descriptors[1], PosixIoRunLoop::Interest::WRITE, [&](int fd, PosixIoRunLoop::Events ready) {
            CHECK(ready.writable_ && !ready.error_);
            CHECK(ran > 0 && ran < 80);
            borrowed = fd;
            loop.Quit();
        });
    CHECK(watch);
    CHECK(loop.TryPost(PosixIoRunLoop::Task([] { throw std::runtime_error("task failure"); })));
    for (int i = 0; i < 80; ++i) {
        CHECK(loop.TryPost(PosixIoRunLoop::Task([&] { ++ran; })));
    }
    try {
        loop.Run();
    } catch (const std::runtime_error&) {
        observedException = true;
    }
    CHECK(observedException);
    loop.Run();
    CHECK(borrowed >= 0 && fcntl(borrowed, F_GETFD) == -1 && errno == EBADF);
    CHECK(!loop.TryPost(PosixIoRunLoop::Task([] {})));
}

/**
 * @brief Report a peer write shutdown as EOF while keeping the opposite direction usable.
 */
void TestSocketHalfClose() {
    std::array<int, 2> sockets{};
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets.data()) == 0);
    const ScopeExit closeSockets([&]() noexcept {
        close(sockets[0]);
        close(sockets[1]);
    });
    for (const int fd : sockets) {
        const int flags = fcntl(fd, F_GETFL);
        CHECK(flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0);
    }
    PosixIoRunLoop loop(1, 1);
    CHECK(loop.Watch(
        sockets[0],
        PosixIoRunLoop::Interest::READ,
        PosixIoRunLoop::WatchMode::ONCE,
        [&](int fd, PosixIoRunLoop::Events ready) {
            CHECK(ready.readable_ && !ready.error_);
#if defined(__APPLE__) || (defined(__linux__) && !defined(__OHOS__)) || defined(POLLRDHUP)
            CHECK(ready.hangup_);
#endif
            char byte = 0;
            CHECK(read(fd, &byte, 1) == 0);
            CHECK(write(fd, "r", 1) == 1);
            CHECK(read(sockets[1], &byte, 1) == 1 && byte == 'r');
            loop.Quit();
        }));
    CHECK(shutdown(sockets[1], SHUT_WR) == 0);
    CHECK(loop.TryPostAt(
        PosixIoRunLoop::Task([] { CHECK(false); }), Deadline::After(3s).GetTimePoint()));
    loop.Run();
}

/**
 * @brief Give already-ready I/O a turn after a callback exhausts the task dispatch time budget.
 */
void TestTaskBatchTimeBudget() {
    PosixIoRunLoop     loop(4, 1);
    std::array<int, 2> descriptors{};
    CHECK(pipe(descriptors.data()) == 0);
    const ScopeExit closePipe([&]() noexcept {
        close(descriptors[0]);
        close(descriptors[1]);
    });

    int completed = 0;
    for (int index = 0; index < 4; ++index) {
        CHECK(loop.TryPost(PosixIoRunLoop::Task([&] {
            std::this_thread::sleep_until(Deadline::After(10ms).GetTimePoint());
            ++completed;
        })));
    }
    CHECK(loop.Watch(
        descriptors[1], PosixIoRunLoop::Interest::WRITE, [&](int, PosixIoRunLoop::Events ready) {
            CHECK(ready.writable_ && completed == 1);
            loop.Quit();
        }));
    loop.Run();
}

/**
 * @brief Wake and reschedule an idle poll from a producer, then cancel and quit across threads.
 */
void TestCrossThreadWake() {
    PosixIoRunLoop     loop(4, 1);
    const auto         runner = loop.GetTaskRunner();
    std::promise<void> entered;
    std::promise<void> scheduledRan;
    std::promise<void> returned;
    auto               enteredFuture   = entered.get_future();
    auto               scheduledFuture = scheduledRan.get_future();
    auto               returnedFuture  = returned.get_future();

    // Quit must wake the poll before discarding a capture that depends on the owner leaving Run().
    std::shared_ptr<void> release(nullptr, [&](void*) noexcept {
        CHECK(returnedFuture.wait_for(3s) == std::future_status::ready);
    });
    CHECK(loop.TryPostAt(
        PosixIoRunLoop::Task([keep = std::move(release)] {
            static_cast<void>(keep);
            CHECK(false);
        }),
        Deadline::TimePoint::max()));
    const auto canceled = loop.TryPostCancelableAt(
        PosixIoRunLoop::Task([] { CHECK(false); }), Deadline::TimePoint::max());
    const auto immediate = loop.TryPostCancelable(PosixIoRunLoop::Task([] { CHECK(false); }));
    CHECK(immediate.IsPending() && immediate.Cancel() && !immediate.IsPending());
    CHECK(loop.TryPost(PosixIoRunLoop::Task([&] { entered.set_value(); })));

    std::thread producer([&] {
        CHECK(!loop.IsOnOwningThread());
        CHECK(enteredFuture.wait_for(3s) == std::future_status::ready);
        CHECK(canceled.Cancel());
        std::this_thread::sleep_for(2ms);
        const auto due = Deadline::Clock::now() + 2ms;
        CHECK(runner.TryPostAt(
            PosixIoRunLoop::Task([&, due] {
                CHECK(loop.IsOnOwningThread());
                CHECK(Deadline::Clock::now() >= due);
                scheduledRan.set_value();
            }),
            due));
        CHECK(scheduledFuture.wait_for(3s) == std::future_status::ready);
        loop.Quit();
    });
    loop.Run();
    returned.set_value();
    producer.join();
}

/**
 * @brief Wake a native I/O wait for a reserved callback and consume the automatic signal.
 */
void TestNativeWaitableEvent() {
    PosixIoRunLoop       loop(2, 1);
    const auto           runner = loop.GetTaskRunner();
    WaitableEvent        entered(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent        event(WaitableEvent::ResetMode::AUTOMATIC);
    WaitableEvent        completed(WaitableEvent::ResetMode::MANUAL);
    WaitableEventWatcher watcher;
    bool                 delivered = false;
    CHECK(watcher.StartWatching(
        event,
        WaitableEventWatcher::EventCallback([&](WaitableEvent* source) {
            CHECK(source == &event && runner.RunsTasksInCurrentSequence());
            delivered = true;
            completed.Signal();
            loop.Quit();
        }),
        runner));

    // Keep the queue free of delayed tasks so a missed wake cannot be concealed by a timer.
    CHECK(runner.TryPost(PosixIoRunLoop::Task([&] { entered.Signal(); })));
    std::thread producer([&] {
        CHECK(entered.WaitUntil(Deadline::After(3s)));
        std::this_thread::sleep_for(10ms);
        event.Signal();
        if (!completed.WaitUntil(Deadline::After(3s))) {
            loop.Quit();
            CHECK(false);
        }
    });
    loop.Run();
    producer.join();
    CHECK(delivered && !event.IsSignaled());
}

/**
 * @brief Check native registration and one-shot read/write aggregation on a socket.
 */
void TestNativeOneShot() {
    std::array<int, 2> sockets{};
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets.data()) == 0);
    const ScopeExit closeSockets([&]() noexcept {
        close(sockets[0]);
        close(sockets[1]);
    });
    CHECK(write(sockets[1], "x", 1) == 1);

#if defined(__APPLE__) || defined(__linux__)
    // Verify the socket is actually handled by the kernel queue on these platforms.
    {
        Detail::IoPoller native;
        const auto       added = native.Register(1, sockets[0], POLLIN | POLLOUT);
        CHECK(added && !added.GetValue());
        const auto ready = native.Wait(0);
        CHECK(ready.size() == 1 && ready.front().id_ == 1);
        CHECK((ready.front().mask_ & (POLLIN | POLLOUT)) == (POLLIN | POLLOUT));
        native.Remove(sockets[0], POLLIN | POLLOUT, false);
        CHECK(native.Wait(0).empty());
    }
#endif

    PosixIoRunLoop          loop(2, 1);
    PosixIoRunLoop::WatchId firstId       = 0;
    int                     firstBorrowed = -1;
    bool                    secondRan     = false;
    const auto              first         = loop.Watch(
        sockets[0],
        PosixIoRunLoop::Interest::READ_WRITE,
        PosixIoRunLoop::WatchMode::ONCE,
        [&](int fd, PosixIoRunLoop::Events events) {
            CHECK(events.readable_ && events.writable_ && !events.error_);
            CHECK(!loop.Unwatch(firstId));
            CHECK(fcntl(fd, F_GETFD) >= 0);
            firstBorrowed = fd;

            // The one-shot slot is available even though the callback and duplicate are live.
            const auto second = loop.Watch(
                sockets[0],
                PosixIoRunLoop::Interest::READ,
                PosixIoRunLoop::WatchMode::ONCE,
                [&](int secondFd, PosixIoRunLoop::Events secondEvents) {
                    CHECK(secondEvents.readable_ && !secondEvents.error_);
                    CHECK(fcntl(firstBorrowed, F_GETFD) == -1 && errno == EBADF);
                    char value = 0;
                    CHECK(read(secondFd, &value, sizeof(value)) == 1 && value == 'x');
                    secondRan = true;
                    loop.Quit();
                });
            CHECK(second && second.GetValue() != firstId);
            throw std::runtime_error("watch callback failure");
        });
    CHECK(first);
    firstId = first.GetValue();
    CHECK(loop.TryPostAt(PosixIoRunLoop::Task([] { CHECK(false); }), Deadline::Clock::now() + 3s));
    try {
        loop.Run();
        CHECK(false);
    } catch (const std::runtime_error&) {
        CHECK(firstBorrowed >= 0);
    }
    loop.Run();
    CHECK(secondRan);
}

/**
 * @brief Verify concurrent posts keep an active native loop awake until every task is run.
 */
void TestConcurrentNativeWake() {
    constexpr std::size_t kProducers        = 4;
    constexpr std::size_t kTasksPerProducer = 512;
    PosixIoRunLoop        loop(65, 1);
    std::size_t           executed = 0;
    CHECK(loop.TryPostAt(PosixIoRunLoop::Task([] { CHECK(false); }), Deadline::Clock::now() + 5s));
    std::array<std::thread, kProducers> producers;
    for (auto& producer : producers) {
        producer = std::thread([&] {
            for (std::size_t index = 0; index < kTasksPerProducer; ++index) {
                PosixIoRunLoop::Task task([&] {
                    if (++executed == kProducers * kTasksPerProducer) {
                        loop.Quit();
                    }
                });
                while (!loop.TryPost(std::move(task))) {
                    std::this_thread::yield();
                }
            }
        });
    }
    loop.Run();
    for (auto& producer : producers) {
        producer.join();
    }
    CHECK(executed == kProducers * kTasksPerProducer);
}

/**
 * @brief Verify that multiple full readiness batches interleave with tasks.
 */
void TestNativeBatchFairness() {
    constexpr std::size_t kWatches = 96;
    std::array<int, 2>    sockets{};
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sockets.data()) == 0);
    const ScopeExit closeSockets([&]() noexcept {
        close(sockets[0]);
        close(sockets[1]);
    });
    PosixIoRunLoop  loop(2, kWatches);
    std::size_t     seen    = 0;
    bool            taskRan = false;
    for (std::size_t index = 0; index < kWatches; ++index) {
        CHECK(loop.Watch(
            sockets[0],
            PosixIoRunLoop::Interest::WRITE,
            PosixIoRunLoop::WatchMode::ONCE,
            [&](int, auto events) {
                CHECK(events.writable_ && !events.error_);
                ++seen;
                if (seen == 1) {
                    CHECK(loop.TryPost(PosixIoRunLoop::Task([&] {
                        CHECK(seen < kWatches);
                        taskRan = true;
                    })));
                }
                if (seen == kWatches) {
                    CHECK(taskRan);
                    loop.Quit();
                }
            }));
    }
    CHECK(loop.TryPostAt(PosixIoRunLoop::Task([] { CHECK(false); }), Deadline::Clock::now() + 3s));
    loop.Run();
    CHECK(seen == kWatches);
}

#if defined(__APPLE__) && TARGET_OS_OSX
/**
 * @brief Verify fallback readiness and removal for a descriptor kqueue may reject.
 */
void TestMacPollFallback() {
    const int device = open("/dev/null", O_RDONLY | O_CLOEXEC);
    CHECK(device >= 0);
    const ScopeExit closeDevice([&]() noexcept { close(device); });

    Detail::IoPoller poller;
    const auto       watch = poller.Register(1, device, POLLIN);
    CHECK(watch);
    if (watch.GetValue()) {
        // Compare the fallback event with the kernel's own result. Darwin can report
        // POLLNVAL for devices that are open but do not support descriptor polling.
        pollfd expected{device, POLLIN, 0};
        CHECK(poll(&expected, 1, 0) == 1 && expected.revents != 0);
        poller.Wake();
        const auto ready = poller.Wait(0);
        CHECK(ready.size() == 1 && ready.front().id_ == 1);
        CHECK(ready.front().mask_ == expected.revents);
    }
    poller.Remove(device, POLLIN, watch.GetValue());
    CHECK(poller.Wait(0).empty());
}
#endif

#ifdef __linux__
/**
 * @brief Verify permanently ready poll-only files and native I/O both make progress.
 */
void TestLinuxPollFallback() {
    constexpr std::size_t kFiles = 72;
    auto      path    = (std::filesystem::temp_directory_path() / "nxr-common-io-XXXXXX").native();
    const int regular = mkstemp(path.data());
    CHECK(regular >= 0);
    const ScopeExit closeRegular([&]() noexcept { close(regular); });
    CHECK(unlink(path.data()) == 0);
    std::array<int, 2> pipeFds{};
    CHECK(pipe(pipeFds.data()) == 0);
    const ScopeExit closePipe([&]() noexcept {
        close(pipeFds[0]);
        close(pipeFds[1]);
    });

    {
        Detail::IoPoller mixed;
        const auto       file = mixed.Register(1, regular, POLLIN);
        const auto       pipe = mixed.Register(2, pipeFds[0], POLLIN);
        CHECK(file && file.GetValue());
        CHECK(pipe && !pipe.GetValue());
        CHECK(write(pipeFds[1], "a", 1) == 1);
        const auto ready = mixed.Wait(0);
        CHECK(ready.size() == 2 && ready[0].id_ == 1 && ready[1].id_ == 2);
        mixed.Remove(regular, POLLIN, true);
        const auto remaining = mixed.Wait(0);
        CHECK(remaining.size() == 1 && remaining.front().id_ == 2);
        mixed.Remove(pipeFds[0], POLLIN, false);
    }

    PosixIoRunLoop           loop(2, kFiles + 1);
    std::array<bool, kFiles> seen{};
    std::size_t              seenCount = 0;
    bool                     pipeSeen  = false;
    for (std::size_t index = 0; index < seen.size(); ++index) {
        CHECK(loop.Watch(regular, PosixIoRunLoop::Interest::READ, [&, index](int, auto events) {
            CHECK(events.readable_ && !events.error_);
            if (!std::exchange(seen[index], true)) {
                ++seenCount;
            }
            if (seenCount == kFiles && pipeSeen) {
                loop.Quit();
            }
        }));
    }
    CHECK(loop.Watch(
        pipeFds[0],
        PosixIoRunLoop::Interest::READ,
        PosixIoRunLoop::WatchMode::ONCE,
        [&](int fd, auto events) {
            CHECK(events.readable_ && !events.error_);
            char byte;
            CHECK(read(fd, &byte, 1) == 1 && byte == 'a');
            pipeSeen = true;
            if (seenCount == kFiles) {
                loop.Quit();
            }
        }));
    CHECK(loop.TryPostAt(PosixIoRunLoop::Task([] { CHECK(false); }), Deadline::Clock::now() + 3s));
    loop.Run();
    CHECK(seenCount == kFiles && pipeSeen);
}
#endif

}  // namespace

/**
 * @brief Run native descriptor and task lifecycle regressions.
 */
void TestPosixIoRunLoop() {
    TestRegistrationLifetime();
    TestFairDispatch();
    TestSocketHalfClose();
    TestTaskBatchTimeBudget();
    TestCrossThreadWake();
    TestNativeWaitableEvent();
    CheckNativeTaskRunnerLifetime(std::make_unique<PosixIoRunLoop>(2, 1));
    TestNativeOneShot();
    TestConcurrentNativeWake();
    TestNativeBatchFairness();
#if defined(__APPLE__) && TARGET_OS_OSX
    TestMacPollFallback();
#endif
#ifdef __linux__
    TestLinuxPollFallback();
#endif
}

}  // namespace XOS::Common::Tests
