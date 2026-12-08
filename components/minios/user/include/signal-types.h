/**
 * @file signal-types.h
 * @brief Sender metadata shared by native signal information layouts.
 */

#ifndef MINIOS_USER_SIGNAL_TYPES_H
#define MINIOS_USER_SIGNAL_TYPES_H

#include "user/include/sys/types.h"

/**
 * @brief POSIX value passed to a real-time signal recipient.
 */
union sigval {
    /**
     * @brief Integer form of the sender's value.
     */
    int sival_int;
    /**
     * @brief Pointer form of the sender's value.
     */
    void* sival_ptr;
};

/**
 * @brief Metadata for a signal sent by a process or emitted on child status change.
 */
struct minios_siginfo_source {
    pid_t pid;
    uid_t uid;

    /**
     * @brief Payload chosen by the signal's origin code.
     */
    union {
        /**
         * @brief Child exit or state change status for SIGCHLD.
         */
        int status;
        /**
         * @brief Sender-supplied opaque payload for SI_QUEUE.
         */
        union sigval value;
    };
};

#endif
