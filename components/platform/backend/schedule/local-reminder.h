/**
 * @file local-reminder.h
 * @brief Describes a reminder delivered as an application notification.
 */

#ifndef NXR_PLATFORM_BACKEND_SCHEDULE_LOCAL_REMINDER_H
#define NXR_PLATFORM_BACKEND_SCHEDULE_LOCAL_REMINDER_H

#include "schedule-time.h"

#include <string>

namespace XOS::Platform {

/**
 * @brief Describes a reminder delivered as an application notification.
 */
struct LocalReminder {
    /**
     * @brief Stable application identifier used to replace or cancel the pending request.
     */
    std::string id_;
    /**
     * @brief Notification title.
     */
    std::string title_;
    /**
     * @brief Notification body.
     */
    std::string text_;
    /**
     * @brief Time at which the operating system may deliver the reminder.
     */
    ScheduleTime time_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_SCHEDULE_LOCAL_REMINDER_H
