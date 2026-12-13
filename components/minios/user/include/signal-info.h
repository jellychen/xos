/**
 * @file signal-info.h
 * @brief Shared handler signatures, signal sets and delivery metadata.
 */

#ifndef MINIOS_USER_SIGNAL_INFO_H
#define MINIOS_USER_SIGNAL_INFO_H

#include "user/include/signal-source.h"

#include <stdint.h>

typedef int      sig_atomic_t;
typedef uint64_t sigset_t;
typedef void (*minios_sighandler_t)(int);

/**
 * @brief Stable AArch64 union payload for user, child or fault signals.
 */
typedef union minios_siginfo_data {
    /**
     * @brief Sender metadata for process and child events.
     */
    struct minios_siginfo_source sender;

    /**
     * @brief Faulting address for memory exceptions.
     */
    void* fault;

    /**
     * @brief Storage preserving the signal payload size.
     */
    unsigned char storage[112];
} minios_siginfo_data;

/**
 * @brief Cause, source and address data delivered to a SA_SIGINFO handler.
 */
typedef struct minios_siginfo {
    /**
     * @brief Delivered signal number.
     */
    int si_signo;

    /**
     * @brief Error associated with signal delivery when applicable.
     */
    int si_errno;

    /**
     * @brief Origin code selecting the payload interpretation.
     */
    int si_code;

    /**
     * @brief Alignment gap before the signal payload.
     */
    int minios_padding;

    /**
     * @brief Variant data interpreted by signal number and origin.
     */
    minios_siginfo_data minios_data;
} siginfo_t;

#endif  // MINIOS_USER_SIGNAL_INFO_H
