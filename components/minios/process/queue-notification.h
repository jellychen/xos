/**
 * @file queue-notification.h
 * @brief Fixed signal notification prefix for queue subscriptions.
 */

#ifndef MINIOS_PROCESS_QUEUE_NOTIFICATION_H
#define MINIOS_PROCESS_QUEUE_NOTIFICATION_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Read only the ABI fields required by signal and silent notifications.
 */
struct QueueNotification {
    /**
     * @brief Opaque signal payload passed back to the subscriber.
     */
    uintptr_t value_;

    /**
     * @brief Signal number, ignored for silent notification.
     */
    unsigned number_;

    /**
     * @brief Notification mode selected by the subscriber.
     */
    int mode_;
};

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_PROCESS_QUEUE_NOTIFICATION_H
