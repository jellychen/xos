/**
 * @file test-process.cc
 * @brief Exercises the native child launch and wait contracts through real subprocesses.
 */

#include "../../../../common/process/process.h"
#include "../../../../common/process/process-pipe.h"
#include "../../../../common/process/subprocess.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/files/atomic-file-writer.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/files/file.h"
#include "../../../../common/files/util.h"
#include "../../../../common/functional/scope-exit.h"
#include "../../../../common/memory/shared-memory-region.h"
#include "../run-tests.h"

#include <array>
#include <chrono>
#include <cstdio>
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
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#include <shellapi.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;
using namespace std::string_view_literals;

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
 * @brief Verify binary duplex I/O, checked status, stream merging and timeout recovery.
 * @param executable Path to this benchmark's child harness.
 */
void CheckSubprocess(const std::filesystem::path& executable) {
    using namespace XOS::Common::Subprocess;
    constexpr std::array<std::string_view, 2> kDuplex{"--process-test-child", "subprocess-duplex"};
    constexpr std::array<std::string_view, 2> kExit{"--process-test-child", "exit"};
    constexpr std::array<std::string_view, 2> kSleep{"--process-test-child", "sleep"};
    std::string                               input(192 * 1024, '\0');
    for (std::size_t index = 0; index < input.size(); ++index) {
        input[index] = static_cast<char>(index % 251);
    }
    const auto both =
        Run(executable,
            kDuplex,
            {.input_ = input, .timeout_ = 10s, .capture_output_ = true, .check_ = true});
    CHECK(both && both.GetValue().ReturnCode() == 0);
    CHECK(both.GetValue().stdout_ == std::string(96 * 1024, 'o') + input);
    CHECK(both.GetValue().stderr_ == std::string(96 * 1024, 'e'));
    CHECK(Call(executable, kExit).GetValue() == 37);
    const auto checked = CheckCall(executable, kExit);
    CHECK(!checked && checked.GetError().code_ == MakeError(Errc::CHILD_FAILED));
    CHECK(checked.GetError().status_->code_ == 37);

    const auto merged = CheckOutput(
        executable,
        kDuplex,
        {.launch_ = {.stderr_ = Redirect::STDOUT}, .input_ = ""sv, .timeout_ = 10s});
    CHECK(merged && merged.GetValue() == std::string(96 * 1024, 'e') + std::string(96 * 1024, 'o'));

    const auto invalid =
        Run(executable, kExit, {.launch_ = {.stdout_ = Redirect::PIPE}, .capture_output_ = true});
    CHECK(!invalid && invalid.GetError().code_ == std::errc::invalid_argument);
    const auto timeout = Run(executable, kSleep, {.timeout_ = 1ms, .capture_output_ = true});
    CHECK(!timeout && timeout.GetError().code_ == std::errc::timed_out);
    CHECK(timeout.GetError().status_.has_value());

    auto sleeping = Popen::Start(executable, kSleep, {.stdout_ = Redirect::PIPE});
    CHECK(sleeping && sleeping.GetValue().GetId() != 0);
    auto& child = sleeping.GetValue();
    CHECK(child.Poll() && !child.Poll().GetValue());
    const auto out = child.Communicate({}, Deadline::After(1ms));
    CHECK(!out && out.GetError() == std::errc::timed_out);
    CHECK(child.Kill());
    const auto final = child.Communicate({}, Deadline::After(5s));
    CHECK(final && final.GetValue().ReturnCode() != 0);

    auto stopping = Popen::Start(executable, kSleep);
    CHECK(stopping && stopping.GetValue().Terminate());
    const auto stopped = stopping.GetValue().Wait(Deadline::After(5s));
    CHECK(stopped);
#ifndef _WIN32
    CHECK(
        stopped.GetValue().kind_ == Process::ExitKind::SIGNALED &&
        stopped.GetValue().code_ == SIGTERM);
#endif
    constexpr std::array<std::string_view, 2> kText{"--process-test-child", "subprocess-text"};
    const auto text = CheckOutput(executable, kText, {.text_ = true});
    CHECK(text && text.GetValue() == "a\nb\nc\n");
#ifdef _WIN32
    const auto shell = RunShell("echo hello&echo world", {.capture_output_ = true, .text_ = true});
#else
    // Android API 21 provides echo, while its system shell has no printf command.
    const auto shell =
        RunShell("echo hello && echo world", {.capture_output_ = true, .text_ = true});
#endif
    CHECK(shell && shell.GetValue().ReturnCode() == 0);
    CHECK(shell.GetValue().stdout_ == "hello\nworld\n");
}

/**
 * @brief Exercise the working directory and replacement environment together.
 * @param executable Path to this benchmark's child harness.
 */
void CheckConfiguredSubprocess(const std::filesystem::path& executable) {
    using namespace XOS::Common::Subprocess;
    auto sandbox = TemporaryDirectory::Create();
    CHECK(sandbox);
    const auto cwd = sandbox.GetValue().Path() / "child-work";
    CHECK(std::filesystem::create_directory(cwd));
    Environment environment{
        {"XOS_SUBPROCESS_CHILD", "replacement"}
    };
#ifdef _WIN32
    if (const auto* system = std::getenv("SystemRoot")) {
        environment.emplace("SystemRoot", system);
    }
#endif
    constexpr std::array<std::string_view, 2> kOptions{
        "--process-test-child", "subprocess-options"};
    const auto result = CheckOutput(
        executable,
        kOptions,
        {
            .launch_ = {
                        .directory_ = cwd, .environment_ = &environment, .stdin_ = Redirect::DEVNULL}
    });
    CHECK(result && result.GetValue() == "replacement");
    CHECK(std::filesystem::is_regular_file(cwd / "child.marker"));
    const auto destination = cwd / "stdout.txt";
    auto file = File::Open(destination, {FileAccess::WRITE, FileDisposition::CREATE_EXCLUSIVE});
    CHECK(file);
    const auto written = CheckCall(
        executable,
        kOptions,
        {
            .launch_ = {
                        .directory_    = cwd,
                        .environment_  = &environment,
                        .stdin_        = Redirect::DEVNULL,
                        .stdout_       = Redirect::FILE,
                        .file_handles_ = {{{}, file.GetValue().GetNativeHandle(), {}}}}
    });
    CHECK(written && !file.GetValue().Close());
    const auto bytes = ReadFile(destination, 64);
    CHECK(bytes && std::string(bytes.GetValue().begin(), bytes.GetValue().end()) == "replacement");

#ifndef _WIN32
    // A colon may occur in the working directory even though it delimits PATH entries.
    const auto searchCwd = sandbox.GetValue().Path() / "child:path";
    CHECK(std::filesystem::create_directories(searchCwd / "tools"));
    std::filesystem::create_symlink(executable, searchCwd / "tools" / "fixture");
    std::filesystem::create_symlink(executable, searchCwd / "local-fixture");
    const RunOptions searchOptions{
        .launch_ = {
                    .directory_   = searchCwd,
                    .environment_ = &environment,
                    .stdin_       = Redirect::DEVNULL,
                    .stdout_      = Redirect::DEVNULL}
    };
    environment.emplace("PATH", "absent:tools");
    CHECK(CheckCall("fixture", kOptions, searchOptions));
    environment.at("PATH") = "absent:";
    CHECK(CheckCall("local-fixture", kOptions, searchOptions));
    environment.at("PATH").clear();
    CHECK(CheckCall("local-fixture", kOptions, searchOptions));
    CHECK(std::filesystem::is_regular_file(searchCwd / "child.marker"));
#endif
    const Environment malformed{
        {"key=invalid", "value"}
    };
    const auto invalid = Popen::Start(executable, kOptions, {.environment_ = &malformed});
    CHECK(!invalid && invalid.GetError() == std::errc::invalid_argument);
    CHECK(!Popen::Start(executable, kOptions, {.directory_ = cwd / "missing"}));
}

/**
 * @brief Exercise manual pipe transfers and the early-close input path.
 * @param executable Path to this benchmark's child harness.
 */
void CheckManualSubprocess(const std::filesystem::path& executable) {
    using namespace XOS::Common::Subprocess;
    constexpr std::array<std::string_view, 2> kManual{"--process-test-child", "subprocess-manual"};
    constexpr std::array<std::string_view, 2> kExit{"--process-test-child", "exit"};
    auto                                      started = Popen::Start(
        executable,
        kManual,
        {.stdin_ = Redirect::PIPE, .stdout_ = Redirect::PIPE, .stderr_ = Redirect::PIPE});
    CHECK(started);
    auto                child = std::move(started).GetValue();
    auto&               empty = started.GetValue();
    std::array<char, 8> read{};
    CHECK(empty.GetId() == 0);
    CHECK(empty.Poll().GetError() == std::errc::bad_file_descriptor);
    CHECK(empty.Kill().GetError() == std::errc::bad_file_descriptor);
    CHECK(empty.Terminate().GetError() == std::errc::bad_file_descriptor);
    CHECK(empty.ReadStdout(read).GetError() == std::errc::bad_file_descriptor);
    CHECK(empty.ReadStderr(read).GetError() == std::errc::bad_file_descriptor);
    CHECK(empty.Communicate().GetError() == std::errc::bad_file_descriptor);
    empty.CloseStdin();

    CHECK(child.WriteStdin("Q").GetValue() == 1);
    child.CloseStdin();
    CHECK(child.Wait(Deadline::After(5s)).GetValue().code_ == 0);
    CHECK(child.Poll().GetValue()->code_ == 0);
    CHECK(child.ReadStdout(read).GetValue() == 1 && read.front() == 'Q');
    CHECK(child.ReadStdout(read).GetValue() == 0);
    CHECK(child.ReadStderr(read).GetValue() == 6);
    CHECK(std::string_view(read.data(), 6) == "manual");
    CHECK(child.WriteStdin("ignored").GetError() == std::errc::bad_file_descriptor);

    auto shell = Popen::StartShell("exit 0");
    CHECK(shell);
    const auto shellId = shell.GetValue().GetId();
    child              = std::move(shell).GetValue();
    CHECK(shell.GetValue().GetId() == 0 && child.GetId() == shellId);
    CHECK(child.Wait(Deadline::After(5s)).GetValue().code_ == 0);
    CHECK(child.Communicate("no stdin pipe"sv).GetError() == std::errc::invalid_argument);
    CHECK(child.ReadStdout(read).GetError() == std::errc::bad_file_descriptor);
    CHECK(child.ReadStderr(read).GetError() == std::errc::bad_file_descriptor);
    CHECK(child.Communicate());
    CHECK(child.Communicate().GetError() == std::errc::invalid_argument);
    const auto early =
        Run(executable, kExit, {.input_ = std::string(192 * 1024, 'x'), .timeout_ = 5s});
    CHECK(early && early.GetValue().ReturnCode() == 37);
    const auto invalidText = Run(executable, kExit, {.input_ = "\xff"sv, .text_ = true});
    CHECK(!invalidText && invalidText.GetError().code_ == std::errc::illegal_byte_sequence);
}

/**
 * @brief Check that malformed options and invalid text produce typed subprocess errors.
 * @param executable Path to this benchmark's child harness.
 */
void CheckSubprocessFailures(const std::filesystem::path& executable) {
    using namespace XOS::Common::Subprocess;
    constexpr std::array<std::string_view, 2> kExit{"--process-test-child", "exit"};
    constexpr auto                            kInvalid = std::errc::invalid_argument;
    CHECK(Popen::Start({}, kExit).GetError() == kInvalid);
    CHECK(Popen::StartShell("exit 0\0exit 1"sv).GetError() == kInvalid);
    CHECK(Popen::StartShell("\xff"sv).GetError() == kInvalid);
    CHECK(Popen::Start(executable, kExit, {.stdin_ = Redirect::STDOUT}).GetError() == kInvalid);
    CHECK(Popen::Start(executable, kExit, {.stdout_ = Redirect::STDOUT}).GetError() == kInvalid);
    CHECK(Popen::Start(executable, kExit, {.stderr_ = Redirect::FILE}).GetError() == kInvalid);
    CHECK(
        Popen::Start(executable, kExit, {.stderr_ = static_cast<Redirect>(255)}).GetError() ==
        kInvalid);

    Options closedStream;
    closedStream.stderr_          = Redirect::FILE;
    closedStream.file_handles_[2] = File::invalid_handle_;
    CHECK(
        Popen::Start(executable, kExit, closedStream).GetError() == std::errc::bad_file_descriptor);

    for (const auto& environment :
         {Environment{{"", "value"}},
          Environment{{"bad\xff", "value"}},
          Environment{{"NAME", "bad\xff"}}}) {
        CHECK(
            Popen::Start(executable, kExit, {.environment_ = &environment}).GetError() == kInvalid);
    }
    CHECK(
        Run(executable, kExit, {.launch_ = {.stdin_ = Redirect::PIPE}, .input_ = "x"sv})
            .GetError()
            .code_ == kInvalid);
    CHECK(
        CheckOutput(executable, kExit, {.launch_ = {.stdout_ = Redirect::PIPE}}).GetError().code_ ==
        kInvalid);
    CHECK(CheckOutput(executable, kExit, {.capture_output_ = true}).GetError().code_ == kInvalid);
    CHECK(CheckOutput(executable, kExit).GetError().code_ == MakeError(Errc::CHILD_FAILED));

    for (const auto stream : {"invalid-stdout"sv, "invalid-stderr"sv}) {
        const std::array arguments{"--process-test-child"sv, stream};
        const auto result = Run(executable, arguments, {.capture_output_ = true, .text_ = true});
        CHECK(!result && result.GetError().code_ == std::errc::illegal_byte_sequence);
        CHECK(result.GetError().status_ && result.GetError().status_->code_ == 0);
        CHECK(result.GetError().stdout_ == (stream == "invalid-stdout" ? "\xff" : ""));
        CHECK(result.GetError().stderr_ == (stream == "invalid-stderr" ? "\xff" : ""));
    }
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

#ifndef _WIN32
/**
 * @brief Verify descriptor exhaustion and rollback without lowering the parent process' limits.
 * @param executable Self executable path.
 */
void CheckDescriptorLimit(const std::filesystem::path& executable) {
    constexpr std::array<std::string_view, 2> kArguments{
        "--process-test-child", "descriptor-limit"};
    const auto result = Subprocess::Run(
        executable,
        kArguments,
        {
            .launch_ =
                {.stdin_  = Subprocess::Redirect::DEVNULL,
                          .stdout_ = Subprocess::Redirect::DEVNULL,
                          .stderr_ = Subprocess::Redirect::DEVNULL},
            .timeout_ = 5s
    });
    CHECK(result && result.GetValue().ReturnCode() == 0);
}

/**
 * @brief Verify a failed pipe relocation closes both descriptors and keeps the primary error.
 * @param executable Native path used to start this child.
 * @return Zero on successful verification or a distinct nonzero code for setup or behavior.
 */
int RunDescriptorLimitChild(const char* executable) {
    const auto region = SharedMemoryRegion::Create(16);
    if (!region) {
        return 1;
    }
    const auto pipe = Detail::OpenProcessPipe(true);
    if (!pipe) {
        return 2;
    }
    Detail::ProcessPipe endpoint(pipe.GetValue()[0]);
    Detail::ProcessPipe duplicate(std::move(endpoint));
    Detail::ProcessPipe peer(pipe.GetValue()[1]);
    if (endpoint || !duplicate || duplicate.Get() != pipe.GetValue()[0] || !peer) {
        return 3;
    }
    const auto directory = TemporaryDirectory::Create();
    CHECK(directory);
    const auto& parent = directory.GetValue().Path();
    const auto  path   = parent / "descriptor-limit-file";
    auto file = File::Open(path, {FileAccess::READ_WRITE, FileDisposition::CREATE_EXCLUSIVE});
    CHECK(file);

    struct rlimit limits{};
    if (getrlimit(RLIMIT_NOFILE, &limits) != 0) {
        return 4;
    }
    const auto original = limits;
    limits.rlim_cur     = 3;
    if (setrlimit(RLIMIT_NOFILE, &limits) != 0) {
        return 5;
    }
    // Let profilers and other exit handlers open files after the fixture finishes.
    const ScopeExit restore([&]() noexcept { CHECK(setrlimit(RLIMIT_NOFILE, &original) == 0); });
    const auto      failedDup  = region.GetValue().DuplicateReadOnlyHandle();
    const auto      failedOpen = Detail::OpenProcessPipe(true);
    if (failedDup || failedDup.GetError() != std::errc::too_many_files_open || failedOpen ||
        failedOpen.GetError() != std::errc::too_many_files_open) {
        return 6;
    }
    // The subprocess wrapper propagates the OS error before publishing a session.
    constexpr auto kExhausted    = std::errc::too_many_files_open;
    const auto     duplicateFile = file.GetValue().Duplicate();
    CHECK(!duplicateFile && duplicateFile.GetError() == kExhausted);
    CHECK(file.GetValue().GetLength().GetValue() == 0);
    const auto failedStorage = SharedMemoryRegion::Create(16, parent);
    CHECK(!failedStorage && failedStorage.GetError() == kExhausted);
    const auto failedStaging = AtomicFileWriter::Open(path);
    CHECK(!failedStaging && failedStaging.GetError() == kExhausted);
    for (const auto redirect : {Subprocess::Redirect::PIPE, Subprocess::Redirect::DEVNULL}) {
        const auto launch = Subprocess::Popen::Start(executable, {}, {.stdin_ = redirect});
        if (launch || launch.GetError() != kExhausted) {
            return 7;
        }
    }
    if (close(STDIN_FILENO) != 0 || close(STDOUT_FILENO) != 0) {
        return 8;
    }
    const auto failedRelocation = Detail::OpenProcessPipe(true);
    if (failedRelocation || (failedRelocation.GetError() != std::errc::too_many_files_open &&
                             failedRelocation.GetError() != std::errc::invalid_argument)) {
        return 9;
    }
    return fcntl(STDIN_FILENO, F_GETFD) == -1 && errno == EBADF &&
                   fcntl(STDOUT_FILENO, F_GETFD) == -1 && errno == EBADF
               ? 0
               : 10;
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
#if !defined(_WIN32) && !defined(COMMON_TEST_EXPECT_UNSUPPORTED_PROCESS)
    if (mode == "descriptor-limit") {
        return RunDescriptorLimitChild(argv[0]);
    }
#endif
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
    if (mode == "subprocess-duplex") {
#ifdef _WIN32
        CHECK(_setmode(_fileno(stdin), _O_BINARY) != -1);
        CHECK(_setmode(_fileno(stdout), _O_BINARY) != -1);
        CHECK(_setmode(_fileno(stderr), _O_BINARY) != -1);
#endif
        const std::string errors(96 * 1024, 'e');
        const std::string output(96 * 1024, 'o');
        CHECK(std::fwrite(errors.data(), 1, errors.size(), stderr) == errors.size());
        CHECK(std::fflush(stderr) == 0);
        CHECK(std::fwrite(output.data(), 1, output.size(), stdout) == output.size());
        CHECK(std::fflush(stdout) == 0);
        std::array<char, 4096> buffer;
        for (;;) {
            const auto count = std::fread(buffer.data(), 1, buffer.size(), stdin);
            CHECK(std::fwrite(buffer.data(), 1, count, stdout) == count);
            if (count != buffer.size()) {
                return std::feof(stdin) ? 0 : 2;
            }
        }
    }
    if (mode == "subprocess-options") {
        const auto* value = std::getenv("XOS_SUBPROCESS_CHILD");
        if (!value || std::fgetc(stdin) != EOF) {
            return 2;
        }
        std::ofstream marker("child.marker");
        marker << value;
        std::fputs(value, stdout);
        return marker ? 0 : 3;
    }
    if (mode == "subprocess-text") {
#ifdef _WIN32
        CHECK(_setmode(_fileno(stdout), _O_BINARY) != -1);
#endif
        return std::fputs("a\r\nb\rc\n", stdout) >= 0 ? 0 : 1;
    }
    if (mode == "subprocess-manual") {
        const int unit = std::fgetc(stdin);
        if (unit == EOF || std::fgetc(stdin) != EOF) {
            return 1;
        }
        return std::fputc(unit, stdout) == EOF || std::fputs("manual", stderr) < 0 ? 2 : 0;
    }
    if (mode == "invalid-stdout" || mode == "invalid-stderr") {
        auto* stream = mode == "invalid-stdout" ? stdout : stderr;
#ifdef _WIN32
        CHECK(_setmode(_fileno(stream), _O_BINARY) != -1);
#endif
        return std::fputc(0xff, stream) == EOF ? 1 : 0;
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
    const auto childError = Subprocess::MakeError(Subprocess::Errc::CHILD_FAILED);
    CHECK(std::string_view(childError.category().name()) == "subprocess");
    CHECK(!childError.message().empty());
    CHECK(childError.category().message(0) != childError.message());
    const auto executable = std::filesystem::absolute(ExecutablePath(argvZero));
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
    const auto subprocess = Subprocess::Run(executable, kArguments, {.capture_output_ = true});
    CHECK(!subprocess && subprocess.GetError().code_ == std::errc::operation_not_supported);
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
    CheckSubprocess(executable);
    CheckConfiguredSubprocess(executable);
    CheckManualSubprocess(executable);
    CheckSubprocessFailures(executable);
#ifdef _WIN32
    CheckCompletedChild(executable, 259, "extended-code");
#else
    CheckCompletedChild(executable, 3, "extended-code");
#endif
    CheckTermination(executable);
    CheckDetachedChild(executable);
#ifndef _WIN32
    CheckDescriptorLimit(executable);
    CheckLostChildOwnership(executable);
    CheckUnsupportedAutoReaping(executable);
#endif
#endif  // COMMON_TEST_EXPECT_UNSUPPORTED_PROCESS
}

}  // namespace XOS::Common::Tests
