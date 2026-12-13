/**
 * @file launch.cc
 * @brief Allocation-free environment lookup and native program launch.
 */

#include "user/launch.h"

#include "abi/startup.h"
#include "user/include/errno.h"
#include "user/include/spawn.h"
#include "user/include/stdlib.h"
#include "user/include/unistd.h"

#include <stdarg.h>

constinit char** environ = nullptr;

/**
 * @brief Looks up an exact environment key without allocating storage.
 * @param name Null-terminated key without an equals sign.
 * @return Borrowed value valid until the environment changes, or null.
 */
extern "C" char* getenv(const char* name) noexcept {
    if (!name || !*name) {
        return nullptr;
    }
    for (auto entry = environ; entry && *entry; ++entry) {
        size_t index = 0;
        while (name[index] && name[index] != '=' && name[index] == (*entry)[index]) {
            ++index;
        }
        if (!name[index] && (*entry)[index] == '=') {
            return *entry + index + 1;
        }
    }
    return nullptr;
}

namespace {

using XOS::MiniOS::Abi::kExecutablePath;
using XOS::MiniOS::Abi::kStartupStrings;

/**
 * @brief Tries candidates directly to avoid separate access checks.
 * @param file Basename or explicit path.
 * @param launch Callback returning a positive lookup error or a negative setup error.
 * @return Zero or the final signed error.
 */
int Search(const char* file, auto&& launch) noexcept {
    if (!file || !*file) {
        return ENOENT;
    }
    size_t length = 0;
    while (file[length]) {
        if (file[length] == '/') {
            return launch(file);
        }
        if (++length >= kExecutablePath) {
            return ENAMETOOLONG;
        }
    }
    const char* start = getenv("PATH");
    if (!start) {
        start = "/bin";
    }
    int failure = ENOENT;
    for (;;) {
        const char* end = start;
        while (*end && *end != ':') {
            ++end;
        }
        const size_t size  = end - start;
        const bool   slash = size && start[size - 1] != '/';
        if (size + slash + length < kExecutablePath) {
            char path[kExecutablePath];
            __builtin_memcpy(path, start, size);
            if (slash) {
                path[size] = '/';
            }
            __builtin_memcpy(path + size + slash, file, length + 1);
            const int error = launch(path);
            if (error == EACCES) {
                failure = EACCES;
            } else if (error != ENOENT && error != ENOTDIR) {
                return error;
            }
        } else if (failure == ENOENT) {
            failure = ENAMETOOLONG;
        }
        if (!*end) {
            return failure;
        }
        start = end + 1;
    }
}

/**
 * @brief Invokes the command interpreter on an unrecognized executable format.
 * @param path Candidate pathname.
 * @param argv Original null-terminated argument vector.
 * @return Positive lookup error or negative interpreter error.
 */
int Replace(const char* path, char* const argv[]) noexcept {
    execve(path, argv, environ);
    if (errno == ENOEXEC) {
        char   shell[]                   = "sh";
        char   stop[]                    = "--";
        char*  args[kStartupStrings + 1] = {shell, stop, const_cast<char*>(path)};
        size_t count                     = 3;
        for (size_t i = 1; argv && argv[0] && argv[i]; ++i) {
            if (count == kStartupStrings) {
                return E2BIG;
            }
            args[count++] = argv[i];
        }
        execve("/bin/sh", args, environ);
        return -errno;
    }

    return errno;
}

/**
 * @brief Interpretation of the variadic argument list.
 */
enum class Mode {
    /**
     * @brief Explicit path with inherited environment.
     */
    DIRECT,

    /**
     * @brief Search PATH and inherit the environment.
     */
    SEARCH_PATH,

    /**
     * @brief Explicit path and explicit environment.
     */
    ENVIRONMENT
};

/**
 * @brief Collects the argument list within the kernel startup bounds.
 * @param mode Path and environment selection.
 * @param file Executable file name.
 * @param first Initial argument or null.
 * @param values Remaining list ending in a null pointer, optionally followed by envp.
 * @return Minus one with errno on failure. Success does not return.
 */
int List(Mode mode, const char* file, const char* first, va_list values) noexcept {
    char*  args[kStartupStrings + 1];
    size_t count = 0;
    for (auto value = first; value; value = va_arg(values, const char*)) {
        if (count == kStartupStrings) {
            errno = E2BIG;
            return -1;
        }
        args[count++] = const_cast<char*>(value);
    }
    args[count] = nullptr;
    if (mode == Mode::SEARCH_PATH) {
        return execvp(file, args);
    }

    return execve(file, args, mode == Mode::ENVIRONMENT ? va_arg(values, char**) : environ);
}
}  // namespace

/**
 * @brief Replaces this program using the current environment.
 * @param path Executable pathname.
 * @param argv Null-terminated argument vector.
 * @return Minus one on failure with errno set. Success does not return.
 */
extern "C" int execv(const char* path, char* const argv[]) noexcept {
    return execve(path, argv, environ);
}

/**
 * @brief Searches PATH for an executable or an interpreter input.
 * @param file Basename or explicit executable pathname.
 * @param argv Null-terminated argument vector.
 * @return Minus one on failure with errno set. Success does not return.
 */
extern "C" int execvp(const char* file, char* const argv[]) noexcept {
    const int result = Search(file, [argv](const char* path) { return Replace(path, argv); });
    errno            = result < 0 ? -result : result;
    return -1;
}

/**
 * @brief Searches PATH until a candidate loads or a setup error occurs.
 * @param pid Receives the child identifier on success.
 * @param file Basename or explicit executable pathname.
 * @param actions Optional ordered descriptor operations.
 * @param attributes Optional initial process settings.
 * @param argv Null-terminated argument vector.
 * @param envp Optional environment for the new image.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnp(
    pid_t*                            pid,
    const char*                       file,
    const posix_spawn_file_actions_t* actions,
    const posix_spawnattr_t*          attributes,
    char* const                       argv[],
    char* const                       envp[]) noexcept {
    const int result = Search(file, [=](const char* path) {
        return XOS::MiniOS::User::SpawnCandidate(pid, path, actions, attributes, argv, envp);
    });
    return result < 0 ? -result : result;
}

/**
 * @brief Collects a terminated argument list and replaces this program.
 * @param path Executable pathname.
 * @param first First argument in the null-terminated list.
 * @return Minus one on failure with errno set. Success does not return.
 */
extern "C" int execl(const char* file, const char* first, ...) noexcept {
    va_list values;
    va_start(values, first);
    const int result = List(Mode::DIRECT, file, first, values);
    va_end(values);
    return result;
}

/**
 * @brief Collects a terminated argument list and searches PATH.
 * @param file Basename or explicit executable pathname.
 * @param first First argument in the null-terminated list.
 * @return Minus one on failure with errno set. Success does not return.
 */
extern "C" int execlp(const char* file, const char* first, ...) noexcept {
    va_list values;
    va_start(values, first);
    const int result = List(Mode::SEARCH_PATH, file, first, values);
    va_end(values);
    return result;
}

/**
 * @brief Uses the explicit environment following the null argument sentinel.
 * @param path Executable pathname.
 * @param first First argument in the null-terminated list.
 * @return Minus one on failure with errno set. Success does not return.
 */
extern "C" int execle(const char* file, const char* first, ...) noexcept {
    va_list values;
    va_start(values, first);
    const int result = List(Mode::ENVIRONMENT, file, first, values);
    va_end(values);
    return result;
}
