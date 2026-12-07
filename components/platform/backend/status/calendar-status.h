/**
 * @file calendar-status.h
 * @brief Access to the calendar and reminders stores.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_CALENDAR_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_CALENDAR_STATUS_H

#include "../result.h"

namespace XOS::Platform {

/**
 * @brief Access to the calendar and reminders stores.
 */
struct CalendarStatus {
    /**
     * @brief Permission and availability for reading calendar events.
     */
    Availability events_ = Availability::UNSUPPORTED;
    /**
     * @brief Permission and availability for using the reminders store.
     */
    Availability reminders_ = Availability::UNSUPPORTED;

    /**
     * @brief Compares snapshots for change detection.
     * @return True when all reported fields are equal.
     */
    bool operator==(const CalendarStatus&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_CALENDAR_STATUS_H
