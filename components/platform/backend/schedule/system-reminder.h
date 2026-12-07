/**
 * @file system-reminder.h
 * @brief Describes a reminder stored in the operating system’s reminder list.
 */

#ifndef NXR_PLATFORM_BACKEND_SCHEDULE_SYSTEM_REMINDER_H
#define NXR_PLATFORM_BACKEND_SCHEDULE_SYSTEM_REMINDER_H

#include "schedule-time.h"

#include <optional>
#include <string>

namespace XOS::Platform {

/**
 * @brief Describes a reminder stored in the operating system’s reminder list.
 */
struct SystemReminder {
    /**
     * @brief Reminder title.
     */
    std::string title_;
    /**
     * @brief Optional descriptive text.
     */
    std::string notes_;
    /**
     * @brief Optional due instant.
     */
    std::optional<ScheduleTime> due_;
    /**
     * @brief Target list identifier, absent to select the platform default.
     */
    std::optional<std::string> list_id_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_SCHEDULE_SYSTEM_REMINDER_H
