/**
 * @file schedule.h
 * @brief Exposes platform scheduling capabilities, values, and completion callbacks.
 */

#ifndef NXR_PLATFORM_SCHEDULE_H
#define NXR_PLATFORM_SCHEDULE_H

#include "result.h"
#include "schedule/calendar-event.h"
#include "schedule/calendar-info.h"
#include "schedule/local-reminder.h"
#include "schedule/schedule-time.h"
#include "schedule/system-reminder.h"

#include <functional>

namespace XOS::Platform {

/**
 * @brief Selects access to a system scheduling service.
 */
enum class ScheduleCapability {
    /**
     * @brief Read calendars and their events.
     */
    READ_CALENDAR,
    /**
     * @brief Create events in a writable calendar.
     */
    WRITE_CALENDAR,
    /**
     * @brief Create a reminder in the system reminder store.
     */
    SYSTEM_REMINDER,
    /**
     * @brief Schedule an application notification.
     */
    LOCAL_NOTIFICATION,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    ReadCalendar      = READ_CALENDAR,
    WriteCalendar     = WRITE_CALENDAR,
    SystemReminder    = SYSTEM_REMINDER,
    LocalNotification = LOCAL_NOTIFICATION,
    /// @}
};

/**
 * @brief Receives the outcome of a permission request or notification submission.
 * @details A completion may run inline or from a platform callback thread. It can call
 * the backend again or request cancellation of subscriptions. Each request delivers at most
 * one result.
 */
using ScheduleCompletion = std::function<void(ActionResult)>;

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_SCHEDULE_H
