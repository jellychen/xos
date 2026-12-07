/**
 * @file calendar-event.h
 * @brief Describes a calendar event snapshot or creation request.
 */

#ifndef NXR_PLATFORM_BACKEND_SCHEDULE_CALENDAR_EVENT_H
#define NXR_PLATFORM_BACKEND_SCHEDULE_CALENDAR_EVENT_H

#include "schedule-time.h"

#include <chrono>
#include <optional>
#include <string>

namespace XOS::Platform {

/**
 * @brief Describes a calendar event snapshot or creation request.
 */
struct CalendarEvent {
    /**
     * @brief Event title.
     */
    std::string title_;
    /**
     * @brief Event starting instant.
     */
    ScheduleTime start_;
    /**
     * @brief Event ending instant, after the start.
     */
    ScheduleTime end_;
    /**
     * @brief Optional descriptive text, empty when omitted.
     */
    std::string notes_;
    /**
     * @brief Target calendar identifier, absent to select the default on creation.
     */
    std::optional<std::string> calendar_id_;
    /**
     * @brief Optional alarm offset in minutes before the event starts.
     */
    std::optional<std::chrono::minutes> alarm_before_;
    /**
     * @brief Native event identifier returned by the backend.
     */
    std::string id_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_SCHEDULE_CALENDAR_EVENT_H
