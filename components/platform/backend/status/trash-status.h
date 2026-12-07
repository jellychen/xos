/**
 * @file trash-status.h
 * @brief Snapshot of the system trash that is visible to the application.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_TRASH_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_TRASH_STATUS_H

#include "status-kind.h"

#include <cstdint>
#include <optional>

namespace XOS::Platform {

/**
 * @brief Snapshot of the system trash that is visible to the application.
 */
struct TrashStatus {
    /**
     * @brief Emptiness within the reported scope.
     */
    TrashState state_ = TrashState::UNKNOWN;
    /**
     * @brief Portion of the operating system trash covered by this read.
     */
    TrashScope scope_ = TrashScope::DESKTOP_USER;
    /**
     * @brief Observed item count, when known.
     */
    std::optional<std::uint64_t> items_;
    /**
     * @brief Occupied storage in bytes, when reported.
     */
    std::optional<std::uint64_t> bytes_;

    /**
     * @brief Compares snapshots for change detection.
     * @return True when all reported fields are equal.
     */
    bool operator==(const TrashStatus&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_TRASH_STATUS_H
