/**
 * @file clipboard-status.h
 * @brief Describes clipboard changes without placing clipboard contents in callbacks.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_CLIPBOARD_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_CLIPBOARD_STATUS_H

#include <cstdint>

namespace XOS::Platform {

/**
 * @brief Contains an opaque revision for the current system clipboard.
 */
struct ClipboardStatus {
    /**
     * @brief Changes when the observer detects new clipboard contents. Compare only for equality.
     */
    std::uint64_t revision_ = 0;

    /**
     * @brief Compares two observed clipboard revisions.
     * @param other Snapshot returned by the same platform.
     * @return True when both observations describe the same revision.
     */
    bool operator==(const ClipboardStatus& other) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_CLIPBOARD_STATUS_H
