/**
 * @file posix-status.h
 * @brief Reads portable POSIX clock and time zone information.
 */

#ifndef NXR_PLATFORM_POSIX_STATUS_H
#define NXR_PLATFORM_POSIX_STATUS_H

#include "status.h"

#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <string_view>

namespace XOS::Platform::Internal {

/**
 * @brief Adds the local UTC offset and obtains the time-zone identifier from TZ or the localtime
 * symlink.
 * @param clock Clock snapshot whose UTC instant determines the applicable offset.
 */
inline void PosixClockStatus(ClockStatus& clock) {
    const auto instant = std::chrono::system_clock::to_time_t(clock.utc_);
    std::tm    local{};
    if (localtime_r(&instant, &local)) {
        clock.utc_offset_ = std::chrono::seconds(local.tm_gmtoff);
    }
    if (const auto* zone = std::getenv("TZ"); zone && *zone) {
        clock.time_zone_ = zone;
        return;
    }
    std::error_code error;
    const auto      target = std::filesystem::read_symlink("/etc/localtime", error).native();
    if (!error) {
        constexpr std::string_view prefix = "zoneinfo/";
        const auto                 offset = target.find(prefix);
        if (offset != std::string::npos) {
            clock.time_zone_ = target.substr(offset + prefix.size());
        }
    }
}

}  // namespace XOS::Platform::Internal

#endif
