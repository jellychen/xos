/**
 * @file fork-exec.cc
 * @brief Starts a configured POSIX child and reports setup or exec failure to the parent.
 */

#include "native-child.h"
#include "pipe-descriptors.h"
#include "../../launch-settings.h"

#include <cerrno>
#include <unistd.h>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Apply validated child-side options after fork using async-signal-safe calls.
 * @param directory Native directory string prepared in the parent, or null.
 * @param settings Optional standard endpoint mapping.
 * @return Zero or the native setup error.
 */
int ConfigureChild(const char* directory, const ProcessLaunchSettings* settings) noexcept {
    if (directory && chdir(directory) != 0) {
        return errno;
    }
    if (settings) {
        for (std::size_t index = 0; index < settings->streams_.size(); ++index) {
            const auto handle = settings->streams_[index];
            const auto source =
                handle == kMergeProcessStream ? STDOUT_FILENO : static_cast<int>(handle);
            if (handle != kInheritProcessStream && dup2(source, static_cast<int>(index)) < 0) {
                return errno;
            }
        }
    }
    return 0;
}

}  // namespace

/**
 * @brief Set up and exec a child with an atomic errno handoff to the parent.
 * @param child Receives any PID that still requires reaping.
 * @param program Absolute executable path prepared before fork.
 * @param argv Null-terminated prepared arguments.
 * @param environment Null-terminated prepared environment.
 * @param settings Optional directory and stream overrides.
 * @return Zero on exec success or a native error.
 */
int ForkExecChild(
    pid_t&                       child,
    const char*                  program,
    char* const                  argv[],
    char* const                  environment[],
    const ProcessLaunchSettings* settings) noexcept {
    int errorPipe[2];
    if (const int error = CreateProcessPipeDescriptors(errorPipe)) {
        return error;
    }
    const char* directory =
        settings && settings->directory_ ? settings->directory_->c_str() : nullptr;
    child = fork();
    if (child == 0) {
        // Only native asynchronous-signal-safe operations can run before replacing the process.
        close(errorPipe[0]);
        int error = ConfigureChild(directory, settings);
        if (error == 0) {
            execve(program, argv, environment);
            error = errno;
        }
        while (write(errorPipe[1], &error, sizeof(error)) < 0 && errno == EINTR) {
        }
        _exit(127);
    }
    const int forkError = child < 0 ? errno : 0;
    close(errorPipe[1]);
    if (forkError != 0) {
        close(errorPipe[0]);
        return forkError;
    }
    int     execError = 0;
    ssize_t bytes;
    do {
        bytes = read(errorPipe[0], &execError, sizeof(execError));
    } while (bytes < 0 && errno == EINTR);
    const int readError = bytes < 0 ? errno : 0;
    close(errorPipe[0]);
    if (bytes == 0) {
        return 0;
    }
    if (readError != 0) {
        return readError;
    }
    return bytes == static_cast<ssize_t>(sizeof(execError)) && execError != 0 ? execError : EIO;
}

}  // namespace XOS::Common::Detail
