/**
 * @file notification.h
 * @brief Provides the upstream Abseil notification API.
 */

#ifndef COMMON_SYNCHRONIZATION_NOTIFICATION_H
#define COMMON_SYNCHRONIZATION_NOTIFICATION_H

#include <absl/synchronization/notification.h>

namespace XOS::Common {

/**
 * @brief Publishes a one-time signal to waiting threads.
 */
using absl::Notification;

}  // namespace XOS::Common

#endif  // COMMON_SYNCHRONIZATION_NOTIFICATION_H
