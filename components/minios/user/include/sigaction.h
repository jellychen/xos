/**
 * @file sigaction.h
 * @brief Handler binding record exposed by the native POSIX signal header.
 */

#ifndef MINIOS_USER_SIGACTION_H
#define MINIOS_USER_SIGACTION_H

/**
 * @brief Signal disposition, handler-time mask and action flags.
 */
struct sigaction {
    union {
        minios_sighandler_t sa_handler;
        void (*sa_sigaction)(int, siginfo_t*, void*);
    };

    sigset_t sa_mask;
    unsigned sa_flags;
};

#endif
