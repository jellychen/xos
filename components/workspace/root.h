/**
 * @file root.h
 * @brief Keeps the canonical root and its optional filesystem identity together.
 */

#ifndef XOS_WORKSPACE_ROOT_H
#define XOS_WORKSPACE_ROOT_H

#include <cstdint>
#include <filesystem>
#include <optional>

namespace XOS::Detail {

/**
 * @brief Built before publication and immutable for the lifetime of all readers.
 */
struct WorkspaceRoot {
    /**
     * @brief Canonical absolute host directory.
     */
    std::filesystem::path path_;

    /**
     * @brief Host volume and directory identifiers when both are supported.
     */
    std::optional<std::uintmax_t> volume_id_;
    std::optional<std::uintmax_t> file_id_;
};

}

#endif
