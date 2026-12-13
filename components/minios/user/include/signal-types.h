/**
 * @file signal-types.h
 * @brief Sender metadata shared by native signal information layouts.
 */

#ifndef MINIOS_USER_SIGNAL_TYPES_H
#define MINIOS_USER_SIGNAL_TYPES_H

#include "user/include/signal-value.h"
#include "user/include/signal-source.h"
#include "user/include/sys/types.h"

#define SIGEV_SIGNAL 0
#define SIGEV_NONE 1
#define SIGEV_THREAD 2
#define SI_MESGQ (-3)

/**
 * @brief Signal notification layout shared with AArch64 applications.
 */
struct sigevent {
    /**
     * @brief Application payload returned with notification.
     */
    union sigval sigev_value;

    /**
     * @brief Signal number for signal-based delivery.
     */
    int sigev_signo;

    /**
     * @brief Requested notification mechanism.
     */
    int sigev_notify;

    /**
     * @brief Callback slot for thread-based notification.
     */
    void (*sigev_notify_function)(union sigval);

    /**
     * @brief Optional thread creation attributes for callbacks.
     */
    int* sigev_notify_attributes;

    /**
     * @brief Padding preserving the notification ABI.
     */
    unsigned char reserved[32];
};

#endif
