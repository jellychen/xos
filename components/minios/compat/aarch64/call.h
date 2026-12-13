/**
 * @file call.h
 * @brief Alternate AArch64 syscall numbers and clone flags used at the ABI boundary.
 */

#ifndef MINIOS_COMPAT_AARCH64_CALL_H
#define MINIOS_COMPAT_AARCH64_CALL_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief compatibility syscall numbers shared by the trap and process dispatch paths.
 */
enum class CompatCall : uint64_t {
    FCNTL                 = 25,
    PREAD                 = 67,
    PSELECT6              = 72,
    PPOLL                 = 73,
    EXIT                  = 93,
    SET_TID_ADDRESS       = 96,
    FUTEX                 = 98,
    NANOSLEEP             = 101,
    CLOCK_GETTIME         = 113,
    CLOCK_GETRES          = 114,
    SCHED_GETSCHEDULER    = 120,
    SCHED_GETPARAM        = 121,
    SCHED_YIELD           = 124,
    SCHED_RR_GET_INTERVAL = 127,
    KILL                  = 129,
    TKILL                 = 130,
    TGKILL                = 131,
    SIGALTSTACK           = 132,
    SIGSUSPEND            = 133,
    SIGACTION             = 134,
    SIGMASK               = 135,
    SIGPENDING            = 136,
    SIGTIMEDWAIT          = 137,
    SIGQUEUEINFO          = 138,
    SIGRETURN             = 139,
    SETPGID               = 154,
    GETPGID               = 155,
    GETSID                = 156,
    SETSID                = 157,
    GETPID                = 172,
    GETPPID               = 173,
    GETTID                = 178,
    MUNMAP                = 215,
    CLONE                 = 220,
    MMAP                  = 222,
    MSYNC                 = 227,
    PRLIMIT64             = 261,
};

/*
 * Encodings of process-creating clone modes with ordinary child exit notification.
 */
constexpr uint64_t kCloneProcess            = 17;
constexpr uint64_t kCloneBorrowAddressSpace = 0x4111;

}  // namespace XOS::MiniOS::Detail

#endif
