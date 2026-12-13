/**
 * @file signal-source.h
 * @brief Sender and child metadata for native signal delivery.
 */

#ifndef MINIOS_USER_SIGNAL_SOURCE_H
#define MINIOS_USER_SIGNAL_SOURCE_H

#include "user/include/sys/types.h"
#include "user/include/signal-value.h"

/**
 * @brief Metadata for a signal sent by a process or emitted on child status change.
 */
struct minios_siginfo_source {
    /**
     * @brief Identifier of the sender or affected child.
     */
    pid_t pid;

    /**
     * @brief User identifier associated with the sender.
     */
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

#endif  // MINIOS_USER_SIGNAL_SOURCE_H
