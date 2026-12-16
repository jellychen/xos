/**
 * @file workspace.h
 * @brief Persistent whole-workspace snapshot descriptor.
 */

#ifndef STRATA_FS_WORKSPACE_H
#define STRATA_FS_WORKSPACE_H

#include <cstddef>
#include <cstdint>
#include <string>

namespace XOS::Strata {

/**
 * @brief Allow 2048 four-byte Unicode scalars in the existing variable-length message.
 */
inline constexpr std::size_t kSnapshotMessageBytes = 8192;

/**
 * @brief Immutable view of the complete workspace at one committed sequence.
 */
struct Snapshot {
    /**
     * @brief Monotonic workspace identifier used for historical reads and rollback.
     */
    std::int64_t version_ = 0;

    /**
     * @brief Creation time in Unix microseconds.
     */
    std::int64_t time_ = 0;

    /**
     * @brief Optional display label. Identification never relies on label uniqueness.
     */
    std::string label_;

    /**
     * @brief Optional free-form version description, including line breaks.
     */
    std::string message_;
};

}

#endif
