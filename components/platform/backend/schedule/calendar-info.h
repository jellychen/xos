/**
 * @file calendar-info.h
 * @brief Identifies a calendar visible to the caller.
 */

#ifndef NXR_PLATFORM_BACKEND_SCHEDULE_CALENDAR_INFO_H
#define NXR_PLATFORM_BACKEND_SCHEDULE_CALENDAR_INFO_H

#include <string>

namespace XOS::Platform {

/**
 * @brief Identifies a calendar visible to the caller.
 */
struct CalendarInfo {
    /**
     * @brief Native identifier accepted when inserting events.
     */
    std::string id_;
    /**
     * @brief Calendar display name.
     */
    std::string title_;
    /**
     * @brief Whether the platform reports that events can be inserted.
     */
    bool writable_ = false;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_SCHEDULE_CALENDAR_INFO_H
