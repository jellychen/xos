/**
 * @file capability.cc
 * @brief Maps Python operation names to the native API compiled for this target.
 */

#include "../../capability.h"
#include "../process-inspection.h"

#include <algorithm>
#include <array>

#ifdef NXR_OS_HAS_POSIX
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace XOS::OS {
namespace {

using namespace std::string_view_literals;

/**
 * @brief os.path operations delegated to XOS::Common::Path.
 */
constexpr std::array kPathNames{
    "basename"sv,   "commonpath"sv, "commonprefix"sv, "dirname"sv,    "expanduser"sv,
    "expandvars"sv, "isabs"sv,      "isdevdrive"sv,   "isjunction"sv, "join"sv,
    "normcase"sv,   "normpath"sv,   "samestat"sv,     "split"sv,      "splitdrive"sv,
    "splitext"sv,   "splitroot"sv,
#ifdef _WIN32
    "isreserved"sv,
#endif
#ifndef __wasi__
    "abspath"sv,    "exists"sv,     "isdir"sv,        "isfile"sv,     "islink"sv,
    "lexists"sv,    "relpath"sv,
#endif
#if !defined(__wasi__) && (defined(_WIN32) || defined(__unix__) || defined(__APPLE__))
    "getatime"sv,   "getctime"sv,   "getmtime"sv,     "getsize"sv,    "ismount"sv,
    "realpath"sv,   "samefile"sv,   "sameopenfile"sv,
#endif
};

#ifdef NXR_OS_HAS_NATIVE
/**
 * @brief Operations implemented by the native filesystem and environment providers.
 */
constexpr std::array kNativeNames{
    "chdir"sv,    "cpu_count"sv, "environ"sv, "get_exec_path"sv, "getcwd"sv, "getenv"sv,
    "getpid"sv,   "link"sv,      "listdir"sv, "mkdir"sv,         "name"sv,   "putenv"sv,
    "readlink"sv, "remove"sv,    "rename"sv,  "replace"sv,       "rmdir"sv,  "scandir"sv,
    "symlink"sv,  "truncate"sv,  "unlink"sv,  "unsetenv"sv,
#if defined(_WIN32) || defined(__APPLE__) || defined(__linux__) || defined(__FreeBSD__) || \
    defined(__NetBSD__) || defined(__OpenBSD__) || defined(__DragonFly__)
    "urandom"sv,
#endif
};
#endif

#ifdef NXR_OS_HAS_LIBC_ENVIRONMENT
/**
 * @brief Environment operations supplied by the sandboxed C runtime.
 */
constexpr std::array kLibcEnvironmentNames{
    "environ"sv,
    "environb"sv,
    "get_exec_path"sv,
    "getenv"sv,
    "getenvb"sv,
    "putenv"sv,
    "unsetenv"sv,
};
#endif

#if defined(NXR_OS_HAS_POSIX) || defined(NXR_OS_HAS_WINDOWS_CRT)
/**
 * @brief Operations implemented by both the POSIX and Windows C runtime backends.
 */
constexpr std::array kDescriptorNames{
#ifdef NXR_OS_HAS_WINDOWS_CRT
    "stat"sv,
    "lstat"sv,
    "fstat"sv,
#endif
#if defined(TIOCGWINSZ) || defined(NXR_OS_HAS_WINDOWS_CRT)
    "get_terminal_size"sv,
#endif
    "closerange"sv,
    "dup2"sv,
    "pipe"sv,
    "readinto"sv,
    "access"sv,
    "chmod"sv,
    "close"sv,
    "fsync"sv,
    "ftruncate"sv,
    "get_inheritable"sv,
    "isatty"sv,
    "lseek"sv,
    "read"sv,
    "set_inheritable"sv,
    "umask"sv,
    "write"sv,
#if defined(F_DUPFD_CLOEXEC) || defined(NXR_OS_HAS_WINDOWS_CRT)
    "dup"sv,
#endif
#if defined(O_CLOEXEC) || defined(NXR_OS_HAS_WINDOWS_CRT)
    "open"sv,
#endif
};
#endif

#ifdef NXR_OS_HAS_POSIX
/**
 * @brief Operations that currently require the POSIX backend.
 */
constexpr std::array kPosixNames{
#ifdef _CS_PATH
    "confstr"sv,
#endif
    "fpathconf"sv, "pathconf"sv,     "sysconf"sv,   "fchdir"sv,  "get_blocking"sv, "pread"sv,
    "pwrite"sv,    "set_blocking"sv,
#ifdef __linux__
    "pipe2"sv,
#endif
    "chown"sv,     "environb"sv,     "fchmod"sv,    "fstat"sv,   "getegid"sv,      "geteuid"sv,
    "getenvb"sv,   "getgid"sv,       "getgroups"sv, "getppid"sv, "getpgrp"sv,      "getuid"sv,
    "lchown"sv,    "lstat"sv,        "stat"sv,      "uname"sv,
};
#endif

#ifdef NXR_OS_HAS_POSIX_PROCESS
/**
 * @brief Process creation and control provided by the target's POSIX runtime.
 */
constexpr std::array kProcessNames{
    "execv"sv,
    "execve"sv,
    "execvp"sv,
    "execvpe"sv,
    "fork"sv,
    "kill"sv,
    "killpg"sv,
    "posix_spawn"sv,
    "posix_spawnp"sv,
    "system"sv,
    "wait"sv,
    "waitpid"sv,
    "waitstatus_to_exitcode"sv,
};
#endif

/**
 * @brief Test for an implemented argument form using the native backend's interfaces.
 * @param name Unqualified Python operation name.
 * @param capability Additional argument form to query.
 * @return True when the argument form is available.
 */
bool SupportsArgument([[maybe_unused]] std::string_view name, Capability capability) noexcept {
    switch (capability) {
    case Capability::FILE_DESCRIPTOR:
#ifdef NXR_OS_HAS_POSIX
        return name == "chdir" || name == "chmod" || name == "pathconf" || name == "stat" ||
               name == "truncate";
#elif defined(NXR_OS_HAS_WINDOWS_CRT)
        return name == "stat" || name == "truncate";
#else
        return false;
#endif
    case Capability::DIRECTORY_DESCRIPTOR:
#if defined(NXR_OS_HAS_POSIX) && defined(AT_FDCWD)
        if (name == "access" || name == "mkdir" || name == "readlink" || name == "remove" ||
            name == "rename" || name == "replace" || name == "symlink" || name == "unlink") {
            return true;
        }
#ifdef O_CLOEXEC
        if (name == "open") {
            return true;
        }
#endif
#ifdef AT_SYMLINK_NOFOLLOW
        if (name == "stat") {
            return true;
        }
#endif
#ifdef AT_SYMLINK_FOLLOW
        if (name == "link") {
            return true;
        }
#endif
#ifdef AT_REMOVEDIR
        if (name == "rmdir") {
            return true;
        }
#endif
#endif
        return false;
    case Capability::NO_FOLLOW_SYMLINKS:
#ifdef NXR_OS_HAS_WINDOWS_CRT
        return name == "stat";
#elif defined(NXR_OS_HAS_POSIX)
        if (name == "chown" || name == "stat") {
            return true;
        }
#if defined(AT_FDCWD) && defined(AT_SYMLINK_NOFOLLOW)
        if (name == "access") {
            return true;
        }
#endif
#ifdef AT_SYMLINK_FOLLOW
        if (name == "link") {
            return true;
        }
#endif
#endif
        return false;
    case Capability::EFFECTIVE_IDS:
#if defined(NXR_OS_HAS_POSIX) && defined(AT_FDCWD) && defined(AT_EACCESS)
        return name == "access";
#else
        return false;
#endif
    case Capability::OPERATION: return false;
    }
    return false;
}

}  // namespace

/**
 * @brief Look up a native capability using the name of the matching Python export.
 * @param name Qualified or unqualified Python name.
 * @param capability Operation or argument form to query.
 * @return True when the requested capability is implemented.
 */
bool Supports(std::string_view name, Capability capability) noexcept {
    if (name.starts_with("os.")) {
        name.remove_prefix(3);
    }
    if (capability != Capability::OPERATION) {
        return SupportsArgument(name, capability);
    }
    if (name == "path" || name == "supports_bytes_environ" || name == "_exit") {
        return true;
    }
    if (name == "get_system_language" || name == "get_system_theme" ||
        name == "subscribe_system_language" || name == "subscribe_system_theme") {
        return true;
    }
#if defined(NXR_OS_HAS_POSIX) || defined(NXR_OS_HAS_WINDOWS_CRT)
    if (name == "get_port_usage" || name == "is_port_occupied" || name == "get_process_info" ||
        name == "force_terminate_process" || name == "get_current_user") {
        return true;
    }
#endif
#ifdef NXR_OS_HAS_PROCESS_INVENTORY
    if (name == "list_processes" || name == "get_parent_process_info") {
        return true;
    }
#endif
#ifdef NXR_OS_HAS_PORT_OWNERS
    if (name == "get_port_owners") {
        return true;
    }
#endif
#if defined(NXR_OS_HAS_NATIVE) || defined(__wasi__) || defined(__EMSCRIPTEN__)
    if (name == "get_system_name") {
        return true;
    }
#endif
#ifdef NXR_OS_HAS_NATIVE
    if (name == "get_system_version") {
        return true;
    }
#endif
    if (name.starts_with("path.")) {
        name.remove_prefix(5);
        return std::find(kPathNames.begin(), kPathNames.end(), name) != kPathNames.end();
    }
#ifdef NXR_OS_HAS_LIBC_DIRECTORY_SCAN
    if (name == "listdir" || name == "scandir") {
        return true;
    }
#endif
#ifdef NXR_OS_HAS_LIBC_ENVIRONMENT
    if (std::find(kLibcEnvironmentNames.begin(), kLibcEnvironmentNames.end(), name) !=
        kLibcEnvironmentNames.end()) {
        return true;
    }
#endif
#ifdef NXR_OS_HAS_NATIVE
    if (std::find(kNativeNames.begin(), kNativeNames.end(), name) != kNativeNames.end()) {
        return true;
    }
#endif
#if defined(NXR_OS_HAS_POSIX) || defined(NXR_OS_HAS_WINDOWS_CRT)
    if (std::find(kDescriptorNames.begin(), kDescriptorNames.end(), name) !=
        kDescriptorNames.end()) {
        return true;
    }
#endif
#ifdef NXR_OS_HAS_POSIX_PROCESS
    if (std::find(kProcessNames.begin(), kProcessNames.end(), name) != kProcessNames.end()) {
        return true;
    }
#endif
#ifdef NXR_OS_HAS_WINDOWS_CRT
    if (name == "system") {
        return true;
    }
#endif
#ifdef NXR_OS_HAS_POSIX
    return std::find(kPosixNames.begin(), kPosixNames.end(), name) != kPosixNames.end();
#else
    return false;
#endif
}

}  // namespace XOS::OS
