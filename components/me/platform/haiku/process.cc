/**
 * @file process.cc
 * @brief Reads the current Haiku team, loaded image and memory areas.
 */

#include "../../native.h"

#include <OS.h>
#include <image.h>

namespace XOS::Me {

/**
 * @brief Reads the runtime process name or executable basename.
 * @return Owned name, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetProcessName() {
    /*
     * The kernel stores the team label separately from the argument preview.
     */
    team_info team{};
    if (get_team_info(B_CURRENT_TEAM, &team) != B_OK || !team.name[0]) {
        return std::nullopt;
    }
    return std::string(team.name);
}

/**
 * @brief Queries the program image independently of its mutable name.
 * @return Owned native image path, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> GetExecutablePath() {
    /*
     * Scan until the main application image appears, skipping libraries and add-ons.
     */
    int32      cookie = 0;
    image_info image{};
    while (get_next_image_info(B_CURRENT_TEAM, &cookie, &image) == B_OK) {
        if (image.type == B_APP_IMAGE) {
            return std::string(image.name);
        }
    }
    return std::nullopt;
}

/**
 * @brief Reads the process creation time.
 * @return Wall clock creation timestamp, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::chrono::system_clock::time_point> GetStartTime() {
    /*
     * Match the team's boot-relative microseconds with the current system clock.
     */
    team_info team{};
    if (get_team_info(B_CURRENT_TEAM, &team) != B_OK) {
        return std::nullopt;
    }
    return std::chrono::system_clock::now() -
           std::chrono::microseconds(system_time() - team.start_time);
}

/**
 * @brief Copies the argument vector exposed by the runtime.
 * @return Owned arguments preserving empty strings, or nullopt if unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<Arguments> GetArguments() {
    /*
     * The native record contains a flattened preview without argument boundaries.
     */
    return std::nullopt;
}

/**
 * @brief Changes the process label where supported, leaving the image path intact.
 * @param name Borrowed nonempty name without NUL, at most 15 bytes on Linux.
 * @return True on success, false on rejection or lack of platform support.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool SetProcessName(std::string_view name) {
    /*
     * The host does not expose a mutable process image label.
     */
    (void)name;
    return false;
}

/**
 * @brief Inspects observable sandbox and container restrictions.
 * @return An owned snapshot with unavailable policy fields left empty.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Restrictions GetRestrictions() {
    return {};
}

namespace Detail {

/**
 * @brief Collects current resident, peak and virtual memory where available.
 * @param usage Caller-owned snapshot to update during this call.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadMemory(ResourceUsage& usage) {
    /*
     * Sum mapped and resident bytes separately across all areas owned by this team.
     * No areas indicates that enumeration was unavailable.
     */
    ssize_t       cookie = 0;
    area_info     area{};
    std::uint64_t mapped   = 0;
    std::uint64_t resident = 0;
    while (get_next_area_info(B_CURRENT_TEAM, &cookie, &area) == B_OK) {
        mapped += area.size;
        resident += area.ram_size;
    }
    if (mapped) {
        usage.virtual_memory_bytes_  = mapped;
        usage.resident_memory_bytes_ = resident;
    }
}

/**
 * @brief Adds platform thread, handle and storage counters.
 * @param usage Caller-owned snapshot to update during this call.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadCounters(ResourceUsage& usage) {
    /*
     * The team record reports live threads directly.
     */
    team_info team{};
    if (get_team_info(B_CURRENT_TEAM, &team) == B_OK) {
        usage.thread_count_ = team.thread_count;
    }
}

}  // namespace Detail

}  // namespace XOS::Me
