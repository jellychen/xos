/**
 * @file schedule-time.h
 * @brief Defines the time representation shared by scheduling operations.
 */

#ifndef NXR_PLATFORM_BACKEND_SCHEDULE_SCHEDULE_TIME_H
#define NXR_PLATFORM_BACKEND_SCHEDULE_SCHEDULE_TIME_H

#include <chrono>

namespace XOS::Platform {

/**
 * @brief Represents an absolute instant on the system clock.
 */
using ScheduleTime = std::chrono::system_clock::time_point;

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_SCHEDULE_SCHEDULE_TIME_H
