/**
 * @file process.cc
 * @brief Implements native process operations through POSIX or the Windows CRT.
 */

#include "../../process.h"
#include "native-path.h"
#include "environment.h"

#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#ifdef NXR_OS_HAS_POSIX_PROCESS
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace XOS::OS {
namespace {

#ifdef NXR_OS_HAS_POSIX_PROCESS
/**
 * @brief Owns null-terminated native strings and their pointer array for a process call.
 * @details Fill the string array before allocating pointers and retain this object until the
 *          native call returns. The pointer array ends with null even for an empty environment.
 */
struct CStringArray {
    /**
     * @brief Owned strings and pointers borrowing their writable buffers.
     */
    std::vector<std::string> strings_;
    std::vector<char*>       pointers_;

    /**
     * @brief Build argv or envp after the owned strings are in their final locations.
     * @return Borrowed null-terminated pointer array.
     */
    char** Get() {
        pointers_.reserve(strings_.size() + 1);
        for (auto& value : strings_) {
            pointers_.push_back(value.data());
        }
        pointers_.push_back(nullptr);
        return pointers_.data();
    }
};

/**
 * @brief Check argv and envp arguments before passing them to libc.
 * @param arguments Process arguments including argv[0].
 * @param environment Explicit environment or null to inherit the live environment.
 * @return Empty error if the inputs are representable.
 */
std::error_code ValidateInputs(
    std::span<const std::string_view> arguments,
    const Environment*                environment) {
    if (arguments.empty() || arguments.front().empty()) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    for (const auto argument : arguments) {
        if (argument.find('\0') != argument.npos) {
            return std::make_error_code(std::errc::invalid_argument);
        }
    }
    if (environment) {
        for (const auto& [name, value] : *environment) {
            if (name.empty() || name.find('=') != name.npos || name.find('\0') != name.npos ||
                value.find('\0') != value.npos) {
                return std::make_error_code(std::errc::invalid_argument);
            }
        }
    }
    return {};
}

/**
 * @brief Prepare a path, argv and environment for a native process operation.
 * @tparam T Operation result payload.
 * @tparam Operation Callable accepting a native pathname, argv and optional envp.
 * @param executable Borrowed executable name or path.
 * @param arguments Process arguments including argv[0].
 * @param environment Explicit environment or null to inherit the live environment.
 * @param operation Native operation to run.
 * @return Operation result or a validation error.
 */
template <class T, class Operation>
Result<T> WithProcessInputs(
    XOS::Common::Path::PathView            executable,
    std::span<const std::string_view> arguments,
    const Environment*                environment,
    Operation&&                       operation) {
    if (const auto error = ValidateInputs(arguments, environment); error) {
        return Result<T>::Failure(error);
    }
    return Detail::WithPath<T>(executable, [&](const auto& native) {
        CStringArray argv;
        argv.strings_.assign(arguments.begin(), arguments.end());
        CStringArray envp;
        if (environment) {
            envp.strings_.reserve(environment->size());
            for (const auto& [name, value] : *environment) {
                envp.strings_.push_back(name + '=' + value);
            }
        }
        return operation(native, argv.Get(), environment ? envp.Get() : nullptr);
    });
}

/**
 * @brief Spawn a child directly or using the native PATH search.
 * @param executable Borrowed executable name or path.
 * @param arguments Process arguments including argv[0].
 * @param environment Explicit child environment or null to inherit the process environment.
 * @param searchPath Whether to let libc resolve an executable name using PATH.
 * @return Child ID or an error.
 */
Result<std::int64_t> Spawn(
    XOS::Common::Path::PathView            executable,
    std::span<const std::string_view> arguments,
    const Environment*                environment,
    bool                              searchPath) {
    // Use an owned snapshot for envp so it stays valid throughout posix_spawn.
    auto snapshot = environment ? Result<Environment>::Success(Environment{}) : GetEnvironment();
    if (!snapshot) {
        return Result<std::int64_t>::Failure(snapshot.GetError());
    }
    const auto spawn = searchPath ? ::posix_spawnp : ::posix_spawn;
    return WithProcessInputs<std::int64_t>(
        executable,
        arguments,
        environment ? environment : &snapshot.GetValue(),
        [spawn, searchPath](const auto& program, char** argv, char** envp) {
            pid_t            child = -1;
            std::unique_lock lock(Detail::EnvironmentMutex(), std::defer_lock);
            if (searchPath) {
                // posix_spawnp uses the calling process's live PATH even with explicit envp.
                lock.lock();
            }
            const int error = spawn(&child, program.c_str(), nullptr, nullptr, argv, envp);
            return error ? Result<std::int64_t>::Failure(
                               std::error_code(error, std::generic_category()))
                         : Result<std::int64_t>::Success(child);
        });
}

/**
 * @brief Search the requested executable list and preserve the first substantive exec error.
 * @param program Native program name or path.
 * @param argv Null-terminated arguments prepared by the caller.
 * @param envp Null-terminated environment.
 * @param environment The environment whose PATH should be searched.
 * @return Native exec error if all candidates fail.
 */
Result<void> ExecSearch(
    const std::filesystem::path& program,
    char**                       argv,
    char**                       envp,
    const Environment*           environment) {
    if (program.has_parent_path()) {
        const int status = ::execve(program.c_str(), argv, envp);
        return Detail::CheckStatus(status);
    }

    const auto directories = GetExecPath(environment);
    if (!directories) {
        return Result<void>::Failure(directories.GetError());
    }
    std::optional<std::error_code> firstFailure;
    auto lastFailure = std::make_error_code(std::errc::no_such_file_or_directory);
    for (const auto& directory : directories.GetValue()) {
        const auto candidate = std::filesystem::path(directory) / program;
        if (candidate.native().find('\0') != std::string::npos) {
            return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
        }
        const int status = ::execve(candidate.c_str(), argv, envp);
        if (status < 0) {
            lastFailure = Detail::ErrnoError();
            if (!firstFailure && lastFailure != std::errc::no_such_file_or_directory &&
                lastFailure != std::errc::not_a_directory) {
                firstFailure = lastFailure;
            }
        }
    }
    return Result<void>::Failure(firstFailure.value_or(lastFailure));
}
#endif

}  // namespace

/**
 * @brief Fork the current process through the native POSIX API.
 * @return Native fork result or an error.
 */
Result<std::int64_t> Fork() noexcept {
#ifdef NXR_OS_HAS_POSIX_PROCESS
    const auto child = ::fork();
    return child < 0 ? Result<std::int64_t>::Failure(Detail::ErrnoError())
                     : Result<std::int64_t>::Success(child);
#else
    return Detail::Unsupported<std::int64_t>();
#endif
}

/**
 * @brief Terminate without unwinding the process.
 * @param status Native process exit status.
 */
void Exit(int status) noexcept {
    std::_Exit(status);
}

/**
 * @brief Spawn without a PATH search.
 * @param executable Borrowed program path.
 * @param arguments Process arguments including argv[0].
 * @param environment Explicit environment or null to inherit the process environment.
 * @return Child ID or an error.
 */
Result<std::int64_t> PosixSpawn(
    [[maybe_unused]] XOS::Common::Path::PathView            executable,
    [[maybe_unused]] std::span<const std::string_view> arguments,
    [[maybe_unused]] const Environment*                environment) {
#ifdef NXR_OS_HAS_POSIX_PROCESS
    return Spawn(executable, arguments, environment, false);
#else
    return Detail::Unsupported<std::int64_t>();
#endif
}

/**
 * @brief Spawn using libc's native executable search rules.
 * @param executable Borrowed program name or path.
 * @param arguments Process arguments including argv[0].
 * @param environment Explicit environment or null to inherit the process environment.
 * @return Child ID or an error.
 */
Result<std::int64_t> PosixSpawnP(
    [[maybe_unused]] XOS::Common::Path::PathView            executable,
    [[maybe_unused]] std::span<const std::string_view> arguments,
    [[maybe_unused]] const Environment*                environment) {
#ifdef NXR_OS_HAS_POSIX_PROCESS
    return Spawn(executable, arguments, environment, true);
#else
    return Detail::Unsupported<std::int64_t>();
#endif
}

/**
 * @brief Replace the process image using the current environment.
 * @param executable Borrowed program path.
 * @param arguments Process arguments including argv[0].
 * @return Native invocation error.
 */
Result<void> ExecV(
    [[maybe_unused]] XOS::Common::Path::PathView            executable,
    [[maybe_unused]] std::span<const std::string_view> arguments) {
#ifdef NXR_OS_HAS_POSIX_PROCESS
    const auto environment = GetEnvironment();
    return environment ? ExecVe(executable, arguments, environment.GetValue())
                       : Result<void>::Failure(environment.GetError());
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Replace the process image with an explicit environment.
 * @param executable Borrowed program path.
 * @param arguments Process arguments including argv[0].
 * @param environment Environment for the next process image.
 * @return Native invocation error.
 */
Result<void> ExecVe(
    [[maybe_unused]] XOS::Common::Path::PathView            executable,
    [[maybe_unused]] std::span<const std::string_view> arguments,
    [[maybe_unused]] const Environment&                environment) {
#ifdef NXR_OS_HAS_POSIX_PROCESS
    return WithProcessInputs<void>(
        executable, arguments, &environment, [](const auto& program, char** argv, char** envp) {
            return Detail::CheckStatus(::execve(program.c_str(), argv, envp));
        });
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Search the live PATH and replace the process image.
 * @param executable Borrowed program name or path.
 * @param arguments Process arguments including argv[0].
 * @return Native invocation error.
 */
Result<void> ExecVp(
    [[maybe_unused]] XOS::Common::Path::PathView            executable,
    [[maybe_unused]] std::span<const std::string_view> arguments) {
#ifdef NXR_OS_HAS_POSIX_PROCESS
    const auto environment = GetEnvironment();
    return environment ? ExecVpe(executable, arguments, environment.GetValue())
                       : Result<void>::Failure(environment.GetError());
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Search an explicit environment's PATH and replace the process image.
 * @param executable Borrowed program name or path.
 * @param arguments Process arguments including argv[0].
 * @param environment Environment for the next process image.
 * @return Native invocation error.
 */
Result<void> ExecVpe(
    [[maybe_unused]] XOS::Common::Path::PathView            executable,
    [[maybe_unused]] std::span<const std::string_view> arguments,
    [[maybe_unused]] const Environment&                environment) {
#ifdef NXR_OS_HAS_POSIX_PROCESS
    return WithProcessInputs<void>(
        executable,
        arguments,
        &environment,
        [&environment](const auto& program, char** argv, char** envp) {
            return ExecSearch(program, argv, envp, &environment);
        });
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Receive an encoded child status from waitpid.
 * @param pid Native process selector.
 * @param options Native wait flags.
 * @return Child ID and status or an error.
 */
Result<WaitResult> WaitPid(
    [[maybe_unused]] std::int64_t pid,
    [[maybe_unused]] int          options) noexcept {
#ifdef NXR_OS_HAS_POSIX_PROCESS
    if (!std::in_range<pid_t>(pid)) {
        return Result<WaitResult>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    int   status = 0;
    pid_t waited;
    do {
        waited = ::waitpid(static_cast<pid_t>(pid), &status, options);
    } while (waited < 0 && errno == EINTR);
    return waited < 0 ? Result<WaitResult>::Failure(Detail::ErrnoError())
                      : Result<WaitResult>::Success(WaitResult{waited, status});
#else
    return Detail::Unsupported<WaitResult>();
#endif
}

/**
 * @brief Convert a terminal POSIX wait status into the portable Python convention.
 * @param status Native wait status.
 * @return Exit code, negative signal number or an error.
 */
Result<int> WaitStatusToExitCode([[maybe_unused]] int status) noexcept {
#ifdef NXR_OS_HAS_POSIX_PROCESS
    if (WIFEXITED(status)) {
        return Result<int>::Success(WEXITSTATUS(status));
    }
    if (WIFSIGNALED(status)) {
        return Result<int>::Success(-WTERMSIG(status));
    }
    return Result<int>::Failure(std::make_error_code(std::errc::invalid_argument));
#else
    return Detail::Unsupported<int>();
#endif
}

/**
 * @brief Send a native signal to the selected process or processes.
 * @param pid Native process selector.
 * @param signal Native signal number.
 * @return Success or a native error.
 */
Result<void> Kill([[maybe_unused]] std::int64_t pid, [[maybe_unused]] int signal) noexcept {
#ifdef NXR_OS_HAS_POSIX_PROCESS
    if (!std::in_range<pid_t>(pid)) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return Detail::CheckStatus(::kill(static_cast<pid_t>(pid), signal));
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Send a native signal to a POSIX process group.
 * @param group POSIX process group selector.
 * @param signal Native signal number.
 * @return Success or a native error.
 */
Result<void> KillPg([[maybe_unused]] std::int64_t group, [[maybe_unused]] int signal) noexcept {
#ifdef NXR_OS_HAS_POSIX_PROCESS
    if (group < 0 || !std::in_range<pid_t>(group)) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return Detail::CheckStatus(::killpg(static_cast<pid_t>(group), signal));
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Run the host's command interpreter and collect its native status.
 * @param command Command text without embedded NUL bytes.
 * @return Native shell status or an error.
 */
Result<int> System([[maybe_unused]] std::string_view command) {
#if defined(NXR_OS_HAS_POSIX_PROCESS) || defined(NXR_OS_HAS_WINDOWS_CRT)
    if (command.find('\0') != command.npos) {
        return Result<int>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#ifdef NXR_OS_HAS_WINDOWS_CRT
    int status;
    try {
        const auto wide = XOS::Common::Path::Detail::MakeNative(command);
        status          = ::_wsystem(wide.c_str());
    } catch (const std::system_error& error) {
        return Result<int>::Failure(error.code());
    }
#else
    const std::string terminated(command);
    const int         status = std::system(terminated.c_str());
#endif
    return status < 0 ? Result<int>::Failure(Detail::ErrnoError()) : Result<int>::Success(status);
#else
    return Detail::Unsupported<int>();
#endif
}

}  // namespace XOS::OS
