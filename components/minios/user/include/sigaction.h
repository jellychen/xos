/**
 * @file sigaction.h
 * @brief Handler binding record exposed by the native POSIX signal header.
 */

#ifndef MINIOS_USER_SIGACTION_H
#define MINIOS_USER_SIGACTION_H

#include "user/include/signal-info.h"

/**
 * @brief Signal disposition, handler-time mask and action flags.
 */
struct sigaction {
    union {
        /**
         * @brief Single-argument handler or special disposition.
         */
        minios_sighandler_t sa_handler;

        /**
         * @brief Extended callback selected by SA_SIGINFO.
         */
        void (*sa_sigaction)(int, siginfo_t*, void*);
    };

    /**
     * @brief Additional signals masked during handler execution.
     */
    sigset_t sa_mask;

    /**
     * @brief Modifiers controlling signal delivery.
     */
    unsigned sa_flags;
};

#endif
