/**
 * @file test-io-run-loop.cc
 * @brief Exercises kernel I/O completions, cancellation, and task scheduling on Windows.
 */

#include "../../../../../common/thread/backend/windows/io-run-loop.h"
#include "../detail/test-native-task-runner.h"
#include "../../../../../common/diagnostics/check.h"

#include <array>
#include <chrono>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <utility>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;
using Task        = SequencedTaskRunner::Task;
using Callback    = WindowsIoRunLoop::CompletionCallback;
using Completion  = WindowsIoRunLoop::Completion;
using OperationId = WindowsIoRunLoop::OperationId;
using Buffer      = std::array<char, 4>;

/**
 * @brief In-process test pipe with an overlapped server read end.
 */
struct Pipe {
    /**
     * @brief Connect a synchronous writer to a distinct overlapped byte pipe.
     */
    Pipe() {
        static unsigned next = 0;
        const auto      name = L"\\\\.\\pipe\\Common.IocpTest." +
                          std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(++next);
        reader_ = CreateNamedPipeW(
            name.c_str(),
            PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            1,
            4096,
            4096,
            0,
            nullptr);
        CHECK(reader_ != INVALID_HANDLE_VALUE);
        writer_ = CreateFileW(
            name.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(writer_ != INVALID_HANDLE_VALUE);
        OVERLAPPED request{};
        CHECK(ConnectNamedPipe(reader_, &request) || GetLastError() == ERROR_PIPE_CONNECTED);
    }

    /**
     * @brief Close the pipe once the loop has drained its borrowed operations.
     */
    ~Pipe() {
        CloseWriter();
        CloseHandle(reader_);
    }

    /**
     * @brief End the peer connection and complete any pending reader operation.
     */
    void CloseWriter() {
        if (writer_ != INVALID_HANDLE_VALUE) {
            CloseHandle(std::exchange(writer_, INVALID_HANDLE_VALUE));
        }
    }

    /**
     * @brief Feed byte-mode data to the tracked native read operations.
     * @param bytes Sequence sent through the synchronous end.
     */
    void Write(std::span<const char> bytes) const {
        DWORD written = 0;
        CHECK(
            WriteFile(writer_, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr));
        CHECK(written == bytes.size());
    }

    HANDLE reader_ = INVALID_HANDLE_VALUE;  ///< Borrowed by the loop while registered.
    HANDLE writer_ = INVALID_HANDLE_VALUE;  ///< Owned synchronous end supplying test bytes.
};

/**
 * @brief Start a read whose synchronous or asynchronous success produces an I/O packet.
 * @param handle Overlapped pipe endpoint.
 * @param request Native request owned by the loop until completion.
 * @param buffer Receive buffer retained by the test or completion callback.
 * @return Empty when a completion packet is expected, otherwise the synchronous error.
 */
std::error_code Read(HANDLE handle, OVERLAPPED& request, std::span<char> buffer) noexcept {
    if (ReadFile(handle, buffer.data(), static_cast<DWORD>(buffer.size()), nullptr, &request)) {
        return {};
    }
    const auto error = GetLastError();
    if (error == ERROR_IO_PENDING) {
        return {};
    }
    return {static_cast<int>(error), std::system_category()};
}

/**
 * @brief Drive a live port with a bounded watchdog for missing completion dispatch.
 * @param loop Owner-thread loop with at least one available task slot.
 */
void RunUntilCompletion(WindowsIoRunLoop& loop) {
    CHECK(loop.GetTaskRunner().TryPostAt(
        Task([] { CHECK(false); }), Deadline::After(4s).GetTimePoint()));
    loop.Run();
}

/**
 * @brief Validate endpoint limits, rollback, packet delivery, and slot reuse after rejection.
 */
void CheckSynchronousDelivery() {
    Pipe             pipe;
    Pipe             other;
    WindowsIoRunLoop loop(2, 1, 1);
    const auto       foreignPort = CreateIoCompletionPort(other.reader_, nullptr, 0, 1);
    CHECK(foreignPort != nullptr);
    const auto foreign = loop.RegisterHandle(other.reader_);
    CHECK(!foreign);
    CloseHandle(foreignPort);

    const auto registration = loop.RegisterHandle(pipe.reader_);
    CHECK(registration);
    const auto id        = registration.GetValue();
    const auto duplicate = loop.RegisterHandle(pipe.reader_);
    CHECK(!duplicate && duplicate.GetError() == std::errc::file_exists);
    const auto full = loop.RegisterHandle(other.reader_);
    CHECK(!full && full.GetError() == std::errc::no_buffer_space);

    const Buffer sent{'b', 'a', 's', 'e'};
    Buffer       input{};
    int          completed = 0;
    Callback     callback([&](Completion completion) {
        CHECK(loop.IsOnOwningThread());
        CHECK(!completion.error_ && completion.bytes_ == sent.size() && input == sent);
        CHECK(loop.UnregisterHandle(id));
        ++completed;
        loop.Quit();
    });
    const auto   failure = loop.Submit(
        id,
        [](HANDLE, OVERLAPPED&) noexcept {
            return std::make_error_code(std::errc::operation_not_supported);
        },
        std::move(callback));
    CHECK(!failure && failure.GetError() == std::errc::operation_not_supported && callback);

    // Data is available before ReadFile, so a synchronous success must still reach the port.
    pipe.Write(sent);
    const auto submitted = loop.Submit(
        id,
        [&](HANDLE handle, OVERLAPPED& operation) noexcept {
            return Read(handle, operation, input);
        },
        std::move(callback));
    CHECK(submitted && !callback && completed == 0);

    const auto busy = loop.UnregisterHandle(id);
    CHECK(!busy && busy.GetError() == std::errc::device_or_resource_busy);
    Callback   rejected([](Completion) { CHECK(false); });
    const auto fullOperations = loop.Submit(
        id,
        [](HANDLE, OVERLAPPED&) noexcept {
            CHECK(false);
            return std::error_code{};
        },
        std::move(rejected));
    CHECK(
        !fullOperations && fullOperations.GetError() == std::errc::no_buffer_space && rejected);

    RunUntilCompletion(loop);
    CHECK(completed == 1);
}

/**
 * @brief Preserve the actual failure error from a native completion with a valid OVERLAPPED.
 */
void CheckFailedCompletion() {
    Pipe             pipe;
    WindowsIoRunLoop loop(1, 1, 1);
    Buffer           input{};
    bool             delivered    = false;
    const auto       registration = loop.RegisterHandle(pipe.reader_);
    CHECK(registration);
    CHECK(loop.Submit(
        registration.GetValue(),
        [&](HANDLE handle, OVERLAPPED& operation) noexcept {
            return Read(handle, operation, input);
        },
        Callback([&](Completion completion) {
            CHECK(
                completion.error_ == std::error_code(ERROR_BROKEN_PIPE, std::system_category()) ||
                completion.error_ ==
                    std::error_code(ERROR_PIPE_NOT_CONNECTED, std::system_category()));
            delivered = true;
            loop.Quit();
        })));
    pipe.CloseWriter();
    RunUntilCompletion(loop);
    CHECK(delivered);
}

/**
 * @brief Cancel an individual native request and reject stale identities after slot reuse.
 */
void CheckCancellationAndReuse() {
    Pipe             pipe;
    WindowsIoRunLoop loop(2, 1, 2);
    const auto       registration = loop.RegisterHandle(pipe.reader_);
    CHECK(registration);
    const auto  id = registration.GetValue();
    Buffer      canceledInput{};
    Buffer      otherInput{};
    Buffer      reusedInput{};
    OperationId canceledId = 0;
    int         completed  = 0;
    bool        canceled   = false;

    const auto delivered = [&](Completion completion) {
        CHECK(canceled && !completion.error_ && completion.bytes_ == 4);
        if (++completed == 2) {
            loop.Quit();
        }
    };
    const auto first = loop.Submit(
        id,
        [&](HANDLE handle, OVERLAPPED& operation) noexcept {
            return Read(handle, operation, canceledInput);
        },
        Callback([&](Completion completion) {
            CHECK(
                !canceled && completion.error_ ==
                                 std::error_code(ERROR_OPERATION_ABORTED, std::system_category()));
            canceled               = true;
            const auto replacement = loop.Submit(
                id,
                [&](HANDLE handle, OVERLAPPED& operation) noexcept {
                    return Read(handle, operation, reusedInput);
                },
                Callback(delivered));
            CHECK(replacement && replacement.GetValue() != canceledId);
            const auto stale = loop.Cancel(canceledId);
            CHECK(stale && !stale.GetValue());
            const std::array<char, 8> message{'b', 'a', 's', 'e', 'i', 'o', 'c', 'p'};
            pipe.Write(message);
        }));
    CHECK(first);
    canceledId = first.GetValue();
    CHECK(loop.Submit(
        id,
        [&](HANDLE handle, OVERLAPPED& operation) noexcept {
            return Read(handle, operation, otherInput);
        },
        Callback(delivered)));

    const auto requested = loop.Cancel(canceledId);
    CHECK(requested && requested.GetValue() && !canceled);
    RunUntilCompletion(loop);
    CHECK(canceled && completed == 2);
}

/**
 * @brief Wake an idle completion port for a delayed task and run it at its steady deadline.
 */
void CheckTaskWake() {
    WindowsIoRunLoop loop(2, 1, 1);
    const auto       runner = loop.GetTaskRunner();
    WaitableEvent    entered(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent    delivered(WaitableEvent::ResetMode::MANUAL);
    CHECK(runner.TryPost(Task([&] { entered.Signal(); })));

    std::thread producer([&] {
        CHECK(entered.WaitUntil(Deadline::After(4s)));
        std::this_thread::sleep_for(10ms);
        const auto due = Deadline::After(20ms);
        CHECK(runner.TryPostAt(
            Task([&, due] {
                CHECK(due.IsExpired() && runner.RunsTasksInCurrentSequence());
                delivered.Signal();
                loop.Quit();
            }),
            due.GetTimePoint()));
        CHECK(delivered.WaitUntil(Deadline::After(4s)));
    });
    loop.Run();
    producer.join();
}

/**
 * @brief Dispatch a kernel completion before a full task backlog finishes.
 */
void CheckFairDispatch() {
    constexpr int    kTasks = 192;
    Pipe             pipe;
    WindowsIoRunLoop loop(kTasks + 1, 1, 1);
    const auto       runner = loop.GetTaskRunner();
    const auto       id     = loop.RegisterHandle(pipe.reader_);
    Buffer           input{};
    int              executed  = 0;
    bool             completed = false;
    CHECK(id);
    for (int index = 0; index < kTasks; ++index) {
        CHECK(runner.TryPost(Task([&] {
            if (++executed == kTasks && completed) {
                loop.Quit();
            }
        })));
    }
    CHECK(loop.Submit(
        id.GetValue(),
        [&](HANDLE handle, OVERLAPPED& operation) noexcept {
            return Read(handle, operation, input);
        },
        Callback([&](Completion completion) {
            CHECK(!completion.error_ && completion.bytes_ == input.size());
            CHECK(executed > 0 && executed < kTasks);
            completed = true;
        })));
    pipe.Write(Buffer{'i', 'o', 'c', 'p'});
    RunUntilCompletion(loop);
    CHECK(completed && executed == kTasks);
}

/**
 * @brief Drain canceled reads while keeping captured buffers alive through shutdown.
 * @param drive Whether a running pump receives a foreign-thread shutdown request.
 */
void CheckDrain(bool drive) {
    Pipe       pipe;
    auto       loop       = std::make_unique<WindowsIoRunLoop>(2, 1, 1);
    const auto registered = loop->RegisterHandle(pipe.reader_);
    CHECK(registered);
    auto                        input    = std::make_shared<Buffer>();
    auto*                       address  = input.get();
    const std::weak_ptr<Buffer> retained = input;
    CHECK(loop->Submit(
        registered.GetValue(),
        [address](HANDLE handle, OVERLAPPED& request) noexcept {
            return Read(handle, request, *address);
        },
        Callback([buffer = std::move(input)](Completion) {
            static_cast<void>(buffer);
            CHECK(false);
        })));
    CHECK(!retained.expired());

    if (drive) {
        WaitableEvent entered(WaitableEvent::ResetMode::MANUAL);
        WaitableEvent drained(WaitableEvent::ResetMode::MANUAL);
        CHECK(loop->GetTaskRunner().TryPost(Task([&] { entered.Signal(); })));
        std::thread quitter([&] {
            CHECK(entered.WaitUntil(Deadline::After(4s)));
            std::this_thread::sleep_for(10ms);
            loop->Quit();
            CHECK(drained.WaitUntil(Deadline::After(4s)));
        });
        loop->Run();
        CHECK(retained.expired());
        drained.Signal();
        quitter.join();
    }
    loop.reset();
    CHECK(retained.expired());
}

}  // namespace

/**
 * @brief Verify real overlapped I/O and wakeups on the Windows port.
 */
void TestWindowsIoRunLoop() {
    CheckSynchronousDelivery();
    CheckFailedCompletion();
    CheckCancellationAndReuse();
    CheckTaskWake();
    CheckFairDispatch();
    CheckDrain(true);
    CheckDrain(false);
    CheckNativeTaskRunnerLifetime(std::make_unique<WindowsIoRunLoop>(2, 1, 1));
}

}  // namespace XOS::Common::Tests
