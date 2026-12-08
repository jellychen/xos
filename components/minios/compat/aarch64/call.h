/**
 * @file call.h
 * @brief Alternate AArch64 syscall numbers and clone flags used at the ABI boundary.
 */

#ifndef MINIOS_COMPAT_AARCH64_CALL_H
#define MINIOS_COMPAT_AARCH64_CALL_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Calls requiring scheduler state in addition to a saved register argument array.
 */
enum class CompatCall : uint64_t {
    PSELECT6        = 72,
    PPOLL           = 73,
    EXIT            = 93,
    SET_TID_ADDRESS = 96,
    FUTEX           = 98,
    NANOSLEEP       = 101,
    KILL            = 129,
    TKILL           = 130,
    TGKILL          = 131,
    SIGALTSTACK     = 132,
    SIGSUSPEND      = 133,
    SIGACTION       = 134,
    SIGMASK         = 135,
    SIGPENDING      = 136,
    SIGTIMEDWAIT    = 137,
    SIGQUEUEINFO    = 138,
    SIGRETURN       = 139,
    SETPGID         = 154,
    GETPGID         = 155,
    GETSID          = 156,
    SETSID          = 157,
    GETPPID         = 173,
    GETTID          = 178,
    CLONE           = 220,
};

// Encodings of process-creating clone modes with ordinary child exit notification.
constexpr uint64_t kCloneProcess            = 17;
constexpr uint64_t kCloneBorrowAddressSpace = 0x4111;

}  // namespace XOS::MiniOS::Detail

#endif
