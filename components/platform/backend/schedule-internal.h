/**
 * @file schedule-internal.h
 * @brief Declares the private adapter for scheduling operations.
 */

#ifndef NXR_PLATFORM_SCHEDULE_INTERNAL_H
#define NXR_PLATFORM_SCHEDULE_INTERNAL_H

#include "backend-internal.h"

namespace XOS::Platform::Internal {

/**
 * @brief Supplies target-specific calendar, reminder and notification operations.
 * @details An empty slot means the target does not implement that operation.
 */
struct ScheduleAdapter {
    // Capability queries and explicit permission requests are separate so reads do not prompt.
    Availability (*query_)(ScheduleCapability)                      = nullptr;
    ActionResult (*access_)(ScheduleCapability, ScheduleCompletion) = nullptr;

    // Calendar providers list visible stores, read a time window, and create entries by store ID.
    Result<std::vector<CalendarInfo>> (*calendars_)()                         = nullptr;
    Result<std::vector<CalendarEvent>> (*events_)(ScheduleTime, ScheduleTime) = nullptr;
    Result<std::string> (*add_event_)(const CalendarEvent&)                   = nullptr;

    // The system reminders store and per-application pending notifications have separate lifetimes.
    Result<std::string> (*add_reminder_)(const SystemReminder&)         = nullptr;
    ActionResult (*schedule_)(const LocalReminder&, ScheduleCompletion) = nullptr;
    ActionResult (*cancel_)(std::string_view)                           = nullptr;
};

/**
 * @brief Selects the process-lifetime scheduling dispatch table for the current target.
 * @return The immutable dispatch table, whose null slots denote unsupported operations.
 */
const ScheduleAdapter& NativeScheduleAdapter();

/**
 * @brief Reports a scheduling result without allowing an application exception to escape.
 * @param completion Callback to notify, or an empty callback for an internal operation.
 * @param result Native or portable scheduling result.
 */
void NotifyScheduleCompletion(const ScheduleCompletion& completion, ActionResult result) noexcept;

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_SCHEDULE_INTERNAL_H
