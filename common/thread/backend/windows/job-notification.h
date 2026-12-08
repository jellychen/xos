/**
 * @file job-notification.h
 * @brief Decodes notifications delivered by Win32 job objects through an I/O completion port.
 */

#ifndef COMMON_THREAD_BACKEND_WINDOWS_JOB_NOTIFICATION_H
#define COMMON_THREAD_BACKEND_WINDOWS_JOB_NOTIFICATION_H

#include <cstdint>
#include <optional>

namespace XOS::Common {

/**
 * @brief One native JOB_OBJECT_MSG_* notification and its message-specific value.
 */
struct WindowsJobNotification {
    /**
     * @brief Win32 message identifier, including values added by newer Windows versions.
     */
    std::uint32_t message_;

    /**
     * @brief Native value from the completion packet, represented as an integer.
     */
    std::uintptr_t value_;

    /**
     * @brief Decode the process identity carried by a documented process notification.
     * @return Process ID, or empty for other messages and values outside the Win32 PID range.
     * @details The process can exit and its identifier can be recycled after the notification.
     */
    [[nodiscard]] std::optional<std::uint32_t> ProcessId() const noexcept;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_BACKEND_WINDOWS_JOB_NOTIFICATION_H
