/**
 * @file platform-linux-command-tests.cc
 * @brief Exercises Linux system-helper deadlines, output limits and child cleanup.
 */

#include "platform/backend/impls/linux/commands.h"
#include "platform/backend/impls/linux/command-output.h"
#include "../../common/functional/scope-exit.h"
#include "../../common/files/temporary-directory.h"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {

using namespace XOS::Platform;
using XOS::Platform::Internal::CollectLinuxCommandOutput;
using XOS::Platform::Internal::RunLinuxCommand;
using XOS::Platform::Internal::StartLinuxCommandStream;
using namespace std::chrono_literals;

/**
 * @brief Stops this test with a useful diagnostic after a failed assertion.
 * @param condition Condition required to pass the test.
 * @param message Diagnostic emitted on failure.
 * @throws std::runtime_error When the condition is false.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Executes a controlled helper mode in this test's subprocess.
 * @param mode Behavior to simulate before exiting.
 * @return Exit code returned to the backend.
 */
int RunFixture(std::string_view mode) {
    if (mode == "success") {
        std::cout << "ready\n";
        return 0;
    }
    if (mode == "denied") {
        std::cerr << "Access denied\n";
        return 1;
    }
    if (mode == "stdin") {
        char byte;
        std::cout << (read(STDIN_FILENO, &byte, 1) == 0 ? "empty\n" : "inherited\n");
        return 0;
    }
    if (mode == "large" || mode == "oversized") {
        const std::size_t size = mode == "large" ? 65536 : 65537;
        std::cout << std::string(size, 'x');
        return 0;
    }
    if (mode == "close-output") {
        close(STDOUT_FILENO);
        close(STDERR_FILENO);
    }
    std::this_thread::sleep_for(4s);
    return 0;
}

/**
 * @brief Leaves a descendant holding the original output pipe after its parent exits.
 * @param lockPath Private file whose lock is held for the descendant's lifetime.
 * @return Zero when the fixture can start the descendant.
 */
int RunOrphanFixture(const char* lockPath) {
    const int file = open(lockPath, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (file < 0 || flock(file, LOCK_EX) != 0) {
        return 1;
    }
    const auto child = fork();
    if (child < 0) {
        return 1;
    }
    if (child > 0) {
        _exit(0);
    }
    std::this_thread::sleep_for(4s);
    close(file);
    return 0;
}

/**
 * @brief Checks the helper error category and the reason reported by the collector.
 * @param result Result of the helper call to validate.
 * @param code Error category required for this case.
 * @param text Required part of the diagnostic.
 */
void ExpectFailure(const Result<std::string>& result, ErrorCode code, std::string_view text) {
    const auto* error = std::get_if<Error>(&result);
    Require(error != nullptr, "The helper operation succeeded unexpectedly");
    if (error->code_ != code || error->message_.find(text) == std::string::npos) {
        throw std::runtime_error("Unexpected helper failure: " + error->message_);
    }
}

/**
 * @brief Verifies that both a stalled pipe and a stalled exit honor the same deadline.
 * @param helper Executable filename resolved from the test's private PATH.
 * @param mode Fixture that holds or closes its output pipe before sleeping.
 */
void CheckDeadline(const std::string& helper, const char* mode) {
    const auto start = std::chrono::steady_clock::now();
    ExpectFailure(
        RunLinuxCommand(helper, {"--fixture", mode}, 400ms), ErrorCode::UNAVAILABLE, "timed out");
    Require(
        std::chrono::steady_clock::now() - start < 3s,
        "Helper collection blocked past its execution deadline");
}

/**
 * @brief Checks that scoped and streaming helpers cannot consume the application's input.
 * @param helper Executable filename resolved from the test's private PATH.
 */
void CheckInputIsolation(const std::string& helper) {
    const int saved = fcntl(STDIN_FILENO, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
    Require(saved >= 0 || errno == EBADF, "Could not preserve test standard input");
    const XOS::Common::ScopeExit restore([saved]() noexcept {
        if (saved >= 0) {
            dup2(saved, STDIN_FILENO);
            close(saved);
        } else {
            close(STDIN_FILENO);
        }
    });
    int                     pipeFds[2];
    Require(pipe(pipeFds) == 0, "Could not create test input pipe");
    const auto written = write(pipeFds[1], "x", 1);
    close(pipeFds[1]);
    const auto input = dup2(pipeFds[0], STDIN_FILENO);
    if (pipeFds[0] != STDIN_FILENO) {
        close(pipeFds[0]);
    }
    Require(written == 1 && input == STDIN_FILENO, "Could not redirect the test input");

    const auto result = RunLinuxCommand(helper, {"--fixture", "stdin"});
    Require(
        std::holds_alternative<std::string>(result) && std::get<std::string>(result) == "empty\n",
        "A synchronous helper received application standard input");
    const auto  running = StartLinuxCommandStream(helper, {"--fixture", "stdin"});
    const auto* stream  = std::get_if<Internal::LinuxCommandStream>(&running);
    Require(stream != nullptr, "Could not start the streaming helper");
    const auto response = CollectLinuxCommandOutput(stream->fd_, stream->child_, 2s);
    Require(
        std::holds_alternative<std::string>(response) &&
            std::get<std::string>(response) == "empty\n",
        "A streaming helper received application standard input");
    char marker;
    Require(read(STDIN_FILENO, &marker, 1) == 1 && marker == 'x', "The test input was consumed");
}

/**
 * @brief Verifies a timeout releases descendants even after the original helper has exited.
 * @param helper Executable filename resolved from the test's private PATH.
 */
void CheckOrphanedHelper(const std::string& helper) {
    const auto directory = XOS::Common::TemporaryDirectory::Create();
    Require(static_cast<bool>(directory), "Could not create a private process fixture directory");
    const auto path = directory.GetValue().Path() / "descendant.lock";
    ExpectFailure(
        RunLinuxCommand(helper, {"--orphan-fixture", path.string()}, 600ms),
        ErrorCode::UNAVAILABLE,
        "timed out");

    const int lock = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    Require(lock >= 0, "The fixture did not start its descendant");
    const XOS::Common::ScopeExit closeLock([lock]() noexcept { close(lock); });
    const auto              deadline = std::chrono::steady_clock::now() + 900ms;
    for (;;) {
        if (flock(lock, LOCK_EX | LOCK_NB) == 0) {
            return;
        }
        Require(
            errno == EWOULDBLOCK && std::chrono::steady_clock::now() < deadline,
            "The command timeout left a descendant running");
        std::this_thread::sleep_for(10ms);
    }
}

}  // namespace

/**
 * @brief Runs the command collector tests or acts as a private helper subprocess.
 * @param argc Number of arguments including the program name.
 * @param argv Executable name and optional fixture arguments.
 * @return Zero on success or nonzero on a failed test.
 */
int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--fixture") {
        return RunFixture(argv[2]);
    }
    if (argc == 3 && std::string_view(argv[1]) == "--orphan-fixture") {
        return RunOrphanFixture(argv[2]);
    }
    try {
        Require(argc >= 1, "The current executable needs a path");
        const auto executable = std::filesystem::canonical(argv[0]);
        const auto helper     = executable.filename().string();
        Require(
            setenv("PATH", executable.parent_path().c_str(), 1) == 0, "Unable to set test PATH");

        const auto success = RunLinuxCommand(helper, {"--fixture", "success"});
        Require(
            std::get_if<std::string>(&success) && std::get<std::string>(success) == "ready\n",
            "The helper's successful output was lost");
        ExpectFailure(
            RunLinuxCommand(helper, {"--fixture", "denied"}),
            ErrorCode::PERMISSION_DENIED,
            "Access denied");
        const auto large = RunLinuxCommand(helper, {"--fixture", "large"});
        Require(
            std::get_if<std::string>(&large) && std::get<std::string>(large).size() == 65536,
            "A response at the output limit must be returned whole");
        ExpectFailure(
            RunLinuxCommand(helper, {"--fixture", "oversized"}),
            ErrorCode::RESOURCE_EXHAUSTED,
            "output limit");

        CheckDeadline(helper, "hold-output");
        CheckDeadline(helper, "close-output");
        CheckInputIsolation(helper);
        CheckOrphanedHelper(helper);
        int status = 0;
        Require(
            waitpid(-1, &status, WNOHANG) == -1 && errno == ECHILD,
            "The collector left behind a running or unreaped child");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
