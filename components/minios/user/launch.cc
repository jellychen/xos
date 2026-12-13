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
 * @brief Try candidates directly so lookup never relies on a prior access check.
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
 * @brief ENOEXEC terminates the search. Only exec*p invokes the command interpreter.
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

enum class Mode {
    Direct,
    SearchPath,
    Environment
};

/**
 * @brief Collect the variadic list within the same bounds as the kernel startup vector.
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
    if (mode == Mode::SearchPath) {
        return execvp(file, args);
    }

    return execve(file, args, mode == Mode::Environment ? va_arg(values, char**) : environ);
}
}  // namespace

extern "C" int execv(const char* path, char* const argv[]) noexcept {
    return execve(path, argv, environ);
}

extern "C" int execvp(const char* file, char* const argv[]) noexcept {
    const int result = Search(file, [argv](const char* path) { return Replace(path, argv); });
    errno            = result < 0 ? -result : result;
    return -1;
}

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

extern "C" int execl(const char* file, const char* first, ...) noexcept {
    va_list values;
    va_start(values, first);
    const int result = List(Mode::Direct, file, first, values);
    va_end(values);
    return result;
}

extern "C" int execlp(const char* file, const char* first, ...) noexcept {
    va_list values;
    va_start(values, first);
    const int result = List(Mode::SearchPath, file, first, values);
    va_end(values);
    return result;
}

extern "C" int execle(const char* file, const char* first, ...) noexcept {
    va_list values;
    va_start(values, first);
    const int result = List(Mode::Environment, file, first, values);
    va_end(values);
    return result;
}
