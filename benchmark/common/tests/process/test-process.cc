/**
 * @file test-process.cc
 * @brief Exercises the native child launch and wait contracts through real subprocesses.
 */

#include "../../../../common/process/process.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/functional/scope-exit.h"
#include "../run-tests.h"

#include <array>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <string>
#include <thread>
#include <utility>

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

#if defined(__APPLE__) && !TARGET_OS_OSX
#define COMMON_TEST_EXPECT_UNSUPPORTED_PROCESS
#endif

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <cerrno>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Arguments covering native quoting and the absence of shell evaluation.
 */
constexpr std::array<std::string_view, 7> kTrickyArguments{
    "",
    "with spaces",
    "starts\"quote",
    "\\before\\\"quote",
    "trail\\\\",
    "$literal; & |",
    "\xe4\xb8\xad",
};

#ifndef COMMON_TEST_EXPECT_UNSUPPORTED_PROCESS
/**
 * @brief Launch another invocation of this test binary and verify argument preservation.
 * @param executable Self executable path.
 * @param expectedExit Exact native exit code expected in the parent.
 * @param mode Child test mode.
 */
void CheckCompletedChild(
    const std::filesystem::path& executable,
    std::uint32_t                expectedExit,
    std::string_view             mode) {
    std::array<std::string_view, kTrickyArguments.size() + 2> arguments;
    arguments[0] = "--process-test-child";
    arguments[1] = mode;
    for (std::size_t index = 0; index < kTrickyArguments.size(); ++index) {
        arguments[index + 2] = kTrickyArguments[index];
    }

    auto created = Process::Launch(executable, arguments);
    CHECK(created);
    auto child = std::move(created).GetValue();
    CHECK(child.IsValid() && child.GetId() != 0 && child.GetId() != Process::CurrentId());
    CHECK(!created.GetValue().IsValid() && created.GetValue().GetId() == 0);
    const auto status = child.WaitUntil(Deadline::After(5s));
    CHECK(status && status.GetValue().kind_ == Process::ExitKind::EXITED);
    CHECK(status.GetValue().code_ == expectedExit);
    const auto cached = child.WaitUntil(Deadline::After(0s));
    CHECK(cached && cached.GetValue().code_ == expectedExit);
    const auto blocking = child.Wait();
    CHECK(blocking && blocking.GetValue().code_ == expectedExit);
    CHECK(child.Terminate());
}

/**
 * @brief Verify that the native launcher inherits the process environment.
 * @param executable Self executable path.
 */
void CheckChildEnvironment(const std::filesystem::path& executable) {
#ifdef _WIN32
    CHECK(SetEnvironmentVariableW(L"XOS_COMMON_PROCESS_TEST", L"value with spaces") != 0);
    const ScopeExit clear([]() noexcept {
        CHECK(SetEnvironmentVariableW(L"XOS_COMMON_PROCESS_TEST", nullptr) != 0);
    });
#else
    CHECK(setenv("XOS_COMMON_PROCESS_TEST", "value with spaces", 1) == 0);
    const ScopeExit clear([]() noexcept { CHECK(unsetenv("XOS_COMMON_PROCESS_TEST") == 0); });
#endif
    constexpr std::array<std::string_view, 2> kArguments{"--process-test-child", "environment"};
    auto                                      child = Process::Launch(executable, kArguments);
    CHECK(child);
    const auto status = child.GetValue().WaitUntil(Deadline::After(5s));
    CHECK(status && status.GetValue().kind_ == Process::ExitKind::EXITED);
    CHECK(status.GetValue().code_ == 0);
}

/**
 * @brief Observe a timeout and explicitly terminate and wait for the same child.
 * @param executable Self executable path.
 */
void CheckTermination(const std::filesystem::path& executable) {
    constexpr std::array<std::string_view, 2> kArguments{"--process-test-child", "sleep"};
    auto                                      result = Process::Launch(executable, kArguments);
    CHECK(result);
    Process child;
    child              = std::move(result).GetValue();
    const auto pending = child.WaitUntil(Deadline::After(2ms));
    CHECK(!pending && pending.GetError() == std::errc::timed_out);
    CHECK(child.Terminate());
    const auto stopped = child.WaitUntil(Deadline::After(5s));
    CHECK(stopped);
#ifdef _WIN32
    CHECK(stopped.GetValue().kind_ == Process::ExitKind::EXITED && stopped.GetValue().code_ == 1);
#else
    CHECK(
        stopped.GetValue().kind_ == Process::ExitKind::SIGNALED &&
        stopped.GetValue().code_ == SIGKILL);
#endif
}

/**
 * @brief Allow a detached child to finish and ensure the reaper leaves other children alone.
 * @param executable Self executable path.
 */
void CheckDetachedChild(const std::filesystem::path& executable) {
    auto temporary = TemporaryDirectory::Create();
    CHECK(temporary);
    const auto gate     = temporary.GetValue().Path() / "start";
    const auto done     = temporary.GetValue().Path() / "done";
    const auto gateText = gate.u8string();
    const auto doneText = done.u8string();

    Process::Id detachedId = 0;
    {
        const std::array<std::string_view, 4> arguments{
            "--process-test-child",
            "detach",
            {reinterpret_cast<const char*>(gateText.data()), gateText.size()},
            {reinterpret_cast<const char*>(doneText.data()), doneText.size()},
        };
        auto child = Process::Launch(executable, arguments);
        CHECK(child);
        detachedId = child.GetValue().GetId();
        // The owner's destructor returns while the child is still waiting for its start marker.
    }

    constexpr std::array<std::string_view, 2> kArguments{"--process-test-child", "exit"};
    auto                                      stillOwned = Process::Launch(executable, kArguments);
    CHECK(stillOwned);
    {
        std::ofstream marker(gate);
        CHECK(marker);
    }
    const auto deadline = Deadline::After(5s);
    while (!std::filesystem::exists(done) && !deadline.IsExpired()) {
        std::this_thread::sleep_for(5ms);
    }
    CHECK(std::filesystem::exists(done));
#ifndef _WIN32
    // WNOWAIT observes ownership without reaping the detached child on behalf of Common.
    const auto pid = static_cast<pid_t>(detachedId);
    for (;;) {
        siginfo_t  status{};
        const auto result =
            waitid(P_PID, static_cast<id_t>(pid), &status, WEXITED | WNOHANG | WNOWAIT);
        if (result == -1 && errno == ECHILD) {
            break;
        }
        CHECK(result == 0 || errno == EINTR);
        CHECK(!deadline.IsExpired());
        std::this_thread::sleep_for(5ms);
    }
#else
    CHECK(detachedId != 0);
#endif
    const auto ownedExit = stillOwned.GetValue().WaitUntil(deadline);
    CHECK(ownedExit && ownedExit.GetValue().code_ == 37);
}

#ifndef _WIN32
/**
 * @brief Verify that losing POSIX wait ownership prevents a subsequent termination request.
 * @param executable Self executable path.
 */
void CheckLostChildOwnership(const std::filesystem::path& executable) {
    constexpr std::array<std::string_view, 2> kArguments{"--process-test-child", "exit"};
    auto                                      created = Process::Launch(executable, kArguments);
    CHECK(created);
    auto&      child  = created.GetValue();
    const auto pid    = static_cast<pid_t>(child.GetId());
    int        status = 0;
    pid_t      waited;
    do {
        waited = waitpid(pid, &status, 0);
    } while (waited < 0 && errno == EINTR);
    CHECK(waited == pid && WIFEXITED(status));
    const auto terminated = child.Terminate();
    CHECK(!terminated && terminated.GetError() == std::errc::no_child_process);
    const auto missing = child.Wait();
    CHECK(!missing && missing.GetError() == std::errc::no_child_process);
}

/**
 * @brief Verify that automatic POSIX reaping is rejected before launching.
 * @param executable Self executable path.
 */
void CheckUnsupportedAutoReaping(const std::filesystem::path& executable) {
    struct sigaction ignored{};
    struct sigaction previous{};
    ignored.sa_handler = SIG_IGN;
    CHECK(sigemptyset(&ignored.sa_mask) == 0);
    CHECK(sigaction(SIGCHLD, &ignored, &previous) == 0);
    const ScopeExit restore([&]() noexcept { CHECK(sigaction(SIGCHLD, &previous, nullptr) == 0); });

    constexpr std::array<std::string_view, 2> kArguments{"--process-test-child", "exit"};
    const auto                                unsupported = Process::Launch(executable, kArguments);
    CHECK(!unsupported && unsupported.GetError() == std::errc::operation_not_supported);
}
#endif

#endif  // COMMON_TEST_EXPECT_UNSUPPORTED_PROCESS

}  // namespace

/**
 * @brief Run a child mode selected by the parent-side process tests.
 * @param argc Number of process arguments.
 * @param argv Native argument vector including argv[0].
 * @return Exit value observable by the parent through the Process API.
 */
int RunProcessTestChild(int argc, char** argv) {
    CHECK(argc >= 3);
    const std::string_view mode(argv[2]);
    if (mode == "sleep") {
        std::this_thread::sleep_for(15s);
        return 0;
    }
    if (mode == "exit") {
        return 37;
    }
    if (mode == "exit-127") {
        return 127;
    }
    if (mode == "environment") {
        const auto* value = std::getenv("XOS_COMMON_PROCESS_TEST");
        return value && std::string_view(value) == "value with spaces" ? 0 : 1;
    }
    if (mode == "detach") {
        CHECK(argc == 5);
#ifdef _WIN32
        int   count         = 0;
        auto* wideArguments = CommandLineToArgvW(GetCommandLineW(), &count);
        CHECK(wideArguments && count == 5);
        const ScopeExit             release([&]() noexcept { LocalFree(wideArguments); });
        const std::filesystem::path gate(wideArguments[3]);
        const std::filesystem::path done(wideArguments[4]);
#else
        const std::filesystem::path gate(argv[3]);
        const std::filesystem::path done(argv[4]);
#endif
        const auto deadline = Deadline::After(5s);
        while (!std::filesystem::exists(gate) && !deadline.IsExpired()) {
            std::this_thread::sleep_for(5ms);
        }
        CHECK(std::filesystem::exists(gate));
        std::ofstream marker(done);
        CHECK(marker);
        return 0;
    }

    CHECK(mode == "args" || mode == "extended-code");
    CHECK(argc == static_cast<int>(kTrickyArguments.size()) + 3);
    for (std::size_t index = 0; index < kTrickyArguments.size() - 1; ++index) {
        CHECK(std::string_view(argv[index + 3]) == kTrickyArguments[index]);
    }
#ifdef _WIN32
    // A narrow main observes the current code page. Check Unicode in the native command line.
    CHECK(std::wstring_view(GetCommandLineW()).ends_with(L"\"\u4e2d\""));
#else
    CHECK(std::string_view(argv[argc - 1]) == kTrickyArguments.back());
#endif
    return mode == "args" ? 37 : 259;
}

/**
 * @brief Run parent-side process lifecycle regressions.
 * @param argvZero Program name used to launch the test harness.
 */
void TestProcesses(const char* argvZero) {
    const auto executable = ExecutablePath(argvZero);
    Process    empty;
    CHECK(!empty.IsValid() && empty.GetId() == 0);
    const auto noWait = empty.Wait();
    CHECK(!noWait && noWait.GetError() == std::errc::bad_file_descriptor);
    const auto noChild = empty.Terminate();
    CHECK(!noChild && noChild.GetError() == std::errc::bad_file_descriptor);

#ifdef COMMON_TEST_EXPECT_UNSUPPORTED_PROCESS
    constexpr std::array<std::string_view, 2> kArguments{"--process-test-child", "exit"};
    const auto                                unsupported = Process::Launch(executable, kArguments);
    CHECK(!unsupported && unsupported.GetError() == std::errc::operation_not_supported);
#else
    constexpr std::array kBadArgument{std::string_view("embedded\0nul", 12)};
    const auto           malformed = Process::Launch(executable, kBadArgument);
    CHECK(!malformed && malformed.GetError() == std::errc::invalid_argument);
    constexpr std::array kInvalidUtf8{std::string_view("\xff")};
    const auto           invalidUtf8 = Process::Launch(executable, kInvalidUtf8);
    CHECK(!invalidUtf8 && invalidUtf8.GetError() == std::errc::invalid_argument);

    auto scratch = TemporaryDirectory::Create();
    CHECK(scratch);
    const auto missing = Process::Launch(scratch.GetValue().Path() / "missing");
    CHECK(!missing);

#ifdef __ANDROID__
    CHECK(missing.GetError() == std::errc::no_such_file_or_directory);
    const auto invalidProgram = scratch.GetValue().Path() / "invalid-program";
    {
        std::ofstream contents(invalidProgram);
        CHECK(contents << "This file is not an executable.\n");
    }
    std::filesystem::permissions(
        invalidProgram, std::filesystem::perms::owner_exec, std::filesystem::perm_options::add);
    const auto invalidFormat = Process::Launch(invalidProgram);
    CHECK(!invalidFormat && invalidFormat.GetError() == std::errc::executable_format_error);
    CheckCompletedChild(executable, 127, "exit-127");
#endif

    CheckCompletedChild(executable, 37, "args");
    CheckChildEnvironment(executable);
#ifdef _WIN32
    CheckCompletedChild(executable, 259, "extended-code");
#else
    CheckCompletedChild(executable, 3, "extended-code");
#endif
    CheckTermination(executable);
    CheckDetachedChild(executable);
#ifndef _WIN32
    CheckLostChildOwnership(executable);
    CheckUnsupportedAutoReaping(executable);
#endif
#endif  // COMMON_TEST_EXPECT_UNSUPPORTED_PROCESS
}

}  // namespace XOS::Common::Tests
