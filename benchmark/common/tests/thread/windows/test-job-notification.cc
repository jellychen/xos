/**
 * @file test-job-notification.cc
 * @brief Exercises native job completion messages through the shared Windows I/O loop.
 */

#include "../../../../../common/thread/backend/windows/io-run-loop.h"
#include "../../../../../common/diagnostics/check.h"

#include <array>
#include <chrono>
#include <limits>
#include <memory>
#include <string>
#include <utility>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;
using Callback = WindowsIoRunLoop::JobCallback;
using JobId    = WindowsIoRunLoop::JobRegistrationId;
using Task     = SequencedTaskRunner::Task;
using Handle   = std::unique_ptr<void, decltype(&CloseHandle)>;

/**
 * @brief Child handle and identity retained to prevent PID reuse during notification tests.
 */
struct ChildProcess {
    Handle process_;  ///< Ownership of the live or terminated child.
    DWORD  id_;       ///< Native PID reported by job messages.
};

/**
 * @brief Create an unnamed job isolated to the test's child processes.
 * @return Handle owned by the test.
 */
Handle MakeJob() {
    Handle job(CreateJobObjectW(nullptr, nullptr), &CloseHandle);
    CHECK(job);
    return job;
}

/**
 * @brief Locate the running test image for child launch and overlapped reads.
 * @return Full Win32 path of the running test executable.
 */
std::wstring ExecutablePath() {
    std::array<wchar_t, 32768> path{};
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    CHECK(length != 0 && length < path.size());
    return std::wstring(path.data(), length);
}

/**
 * @brief Launch this test executable in child mode and assign it to its job before it runs.
 * @param job Native job handle controlled by the test.
 * @return Child's process handle and PID.
 */
ChildProcess StartJobChild(HANDLE job) {
    const auto   path    = ExecutablePath();
    std::wstring command = L"\"" + path + L"\" --common-job-notification-child";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    CHECK(CreateProcessW(
        path.c_str(),
        command.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_SUSPENDED | CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &startup,
        &info));

    Handle process(info.hProcess, &CloseHandle);
    Handle thread(info.hThread, &CloseHandle);
    if (!AssignProcessToJobObject(job, process.get()) ||
        ResumeThread(thread.get()) == std::numeric_limits<DWORD>::max()) {
        TerminateProcess(process.get(), 1);
        WaitForSingleObject(process.get(), 5000);
        CHECK(false);
    }
    return {std::move(process), info.dwProcessId};
}

/**
 * @brief Verify that a test child reached the exit path.
 * @param child Native process whose ID remains valid while checking notifications.
 */
void WaitForJobChild(const ChildProcess& child) {
    CHECK(WaitForSingleObject(child.process_.get(), 5000) == WAIT_OBJECT_0);
    DWORD code = 1;
    CHECK(GetExitCodeProcess(child.process_.get(), &code) && code == 0);
}

/**
 * @brief Interpret known PID messages without assigning meaning to unrecognized values.
 */
void CheckJobDecoding() {
    const WindowsJobNotification pid{JOB_OBJECT_MSG_NOTIFICATION_LIMIT, 317};
    const WindowsJobNotification empty{JOB_OBJECT_MSG_ACTIVE_PROCESS_ZERO, 0};
    const WindowsJobNotification unknown{0x7fffffffU, 317};
    const WindowsJobNotification zeroPid{JOB_OBJECT_MSG_EXIT_PROCESS, 0};
    CHECK(pid.ProcessId() == 317);
    CHECK(!empty.ProcessId() && !unknown.ProcessId() && !zeroPid.ProcessId());
    CHECK(unknown.message_ == 0x7fffffffU && unknown.value_ == 317);
#if UINTPTR_MAX > UINT32_MAX
    const WindowsJobNotification oversized{
        JOB_OBJECT_MSG_NEW_PROCESS, std::uintptr_t{std::numeric_limits<std::uint32_t>::max()} + 1};
    CHECK(!oversized.ProcessId());
#endif
}

/**
 * @brief Verify native rejection rolls back registration storage and preserves the callback.
 */
void CheckFailedRegistration() {
    WindowsIoRunLoop loop(1, 2, 1);
    const auto       job = MakeJob();
    Handle           wrongType(CreateEventW(nullptr, TRUE, FALSE, nullptr), &CloseHandle);
    CHECK(wrongType);
    Callback   callback([](const WindowsJobNotification&) { CHECK(false); });
    const auto failed = loop.RegisterJobObject(wrongType.get(), std::move(callback));
    CHECK(!failed && callback);

    const auto registered = loop.RegisterJobObject(job.get(), std::move(callback));
    CHECK(registered && !callback);
    Callback   duplicate([](const WindowsJobNotification&) { CHECK(false); });
    const auto alreadyBound = loop.RegisterJobObject(job.get(), std::move(duplicate));
    CHECK(!alreadyBound && duplicate);

    const auto other = MakeJob();
    CHECK(loop.RegisterJobObject(other.get(), std::move(duplicate)) && !duplicate);

    // Job registrations and file registrations compete for the same handle slots.
    const auto exhausted = loop.RegisterHandle(wrongType.get());
    CHECK(!exhausted && exhausted.GetError() == std::errc::no_buffer_space);
}

/**
 * @brief Ignore queued messages after revocation and allow a handler to unregister itself.
 * @return Whether the native runtime supports job completion port detachment.
 */
bool CheckJobDelivery() {
    // One port must dispatch both process notifications and an overlapped file read.
    Handle file(
        CreateFileW(
            ExecutablePath().c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED,
            nullptr),
        &CloseHandle);
    CHECK(file.get() != INVALID_HANDLE_VALUE);
    std::array<char, 2>      signature{};
    WindowsIoRunLoop         loop(1, 2, 1);
    const auto               runner       = loop.GetTaskRunner();
    auto                     job          = MakeJob();
    auto                     firstCapture = std::make_shared<int>(1);
    const std::weak_ptr<int> weakFirst    = firstCapture;
    const auto               old          = loop.RegisterJobObject(
        job.get(), Callback([keep = std::move(firstCapture)](const WindowsJobNotification&) {
            static_cast<void>(keep);
            CHECK(false);
        }));
    CHECK(old);
    const auto previousChild = StartJobChild(job.get());
    WaitForJobChild(previousChild);

    // The first child's native packets have not been dispatched. Use a distinct job for the
    // next registration, so any old notification would carry the previous child's process ID.
    const auto detached = loop.UnregisterJobObject(old.GetValue());
    CHECK(detached || detached.GetError() == std::errc::operation_not_supported);
    CHECK(weakFirst.expired());
    job = MakeJob();

    JobId                    liveId      = 0;
    DWORD                    expectedPid = 0;
    bool                     added       = false;
    bool                     exited      = false;
    bool                     empty       = false;
    bool                     readImage   = false;
    auto                     capture     = std::make_shared<int>(42);
    const std::weak_ptr<int> weakCapture = capture;
    const auto               current     = loop.RegisterJobObject(
        job.get(), Callback([&, keep = std::move(capture)](const WindowsJobNotification& event) {
            CHECK(runner.RunsTasksInCurrentSequence());
            const auto pid = event.ProcessId();
            CHECK(pid != previousChild.id_);
            // A runtime may start helper processes that inherit the test child's job.
            if (event.message_ == JOB_OBJECT_MSG_NEW_PROCESS && pid == expectedPid) {
                CHECK(!added);
                added = true;
            } else if (event.message_ == JOB_OBJECT_MSG_EXIT_PROCESS && pid == expectedPid) {
                CHECK(!exited);
                exited = true;
            } else if (event.message_ == JOB_OBJECT_MSG_ACTIVE_PROCESS_ZERO) {
                CHECK(!empty && event.value_ == 0 && !event.ProcessId());
                empty = true;
            }

            if (added && exited && empty) {
                const auto status = loop.UnregisterJobObject(liveId);
                CHECK(status || status.GetError() == std::errc::operation_not_supported);
                CHECK(*keep == 42 && !weakCapture.expired());
                if (readImage) {
                    loop.Quit();
                }
            }
        }));
    CHECK(current && current.GetValue() != old.GetValue());
    liveId              = current.GetValue();
    const auto endpoint = loop.RegisterHandle(file.get());
    CHECK(endpoint);
    CHECK(loop.Submit(
        endpoint.GetValue(),
        [&](HANDLE input, OVERLAPPED& request) noexcept -> std::error_code {
            if (ReadFile(
                    input,
                    signature.data(),
                    static_cast<DWORD>(signature.size()),
                    nullptr,
                    &request)) {
                return {};
            }
            const auto error = GetLastError();
            return error == ERROR_IO_PENDING
                       ? std::error_code{}
                       : std::error_code(static_cast<int>(error), std::system_category());
        },
        WindowsIoRunLoop::CompletionCallback([&](WindowsIoRunLoop::Completion result) {
            CHECK(!result.error_ && result.bytes_ == signature.size());
            CHECK((signature == std::array{'M', 'Z'}));
            readImage = true;
            if (added && exited && empty) {
                loop.Quit();
            }
        })));
    const auto child = StartJobChild(job.get());
    expectedPid      = child.id_;
    job.reset();

    CHECK(runner.TryPostAt(Task([] { CHECK(false); }), Deadline::After(5s).GetTimePoint()));
    loop.Run();
    CHECK(added && exited && empty && readImage && weakCapture.expired());
    WaitForJobChild(child);
    return static_cast<bool>(detached);
}

/**
 * @brief Revoke queued messages and release a native association when the loop closes.
 * @param drive True to let Run release the job after Quit, otherwise use destruction.
 * @param supportsDetach Whether the runtime accepts native job detachment.
 */
void CheckJobShutdown(bool drive, bool supportsDetach) {
    const auto               job      = MakeJob();
    auto                     capture  = std::make_shared<int>(1);
    const std::weak_ptr<int> retained = capture;
    {
        WindowsIoRunLoop loop(1, 1, 1);
        CHECK(loop.RegisterJobObject(
            job.get(), Callback([keep = std::move(capture)](const WindowsJobNotification&) {
                static_cast<void>(keep);
                CHECK(false);
            })));
        const auto child = StartJobChild(job.get());
        WaitForJobChild(child);
        if (drive) {
            loop.Quit();
            loop.Run();
            CHECK(retained.expired());
        }
    }
    CHECK(retained.expired());

    if (supportsDetach) {
        // The original handle is still open. A second loop can attach only after cleanup.
        WindowsIoRunLoop replacement(1, 1, 1);
        CHECK(replacement.RegisterJobObject(
            job.get(), Callback([](const WindowsJobNotification&) {})));
    }
}

}  // namespace

/**
 * @brief Check process events, capacity, stale packets and native job teardown.
 */
void TestWindowsJobNotifications() {
    CheckJobDecoding();
    CheckFailedRegistration();
    const auto supportsDetach = CheckJobDelivery();
    CheckJobShutdown(true, supportsDetach);
    CheckJobShutdown(false, supportsDetach);
}

}  // namespace XOS::Common::Tests
