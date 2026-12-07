/**
 * @file mount.h
 * @brief Backing storage registered at one virtual mount point.
 */

#ifndef NXR_ROF_MOUNT_H
#define NXR_ROF_MOUNT_H

#include "archive.h"

#include <variant>

namespace XOS::Rof::Detail {

/**
 * @brief Immutable mount snapshot shared by readers outside the registry lock.
 */
struct Mount {
    /**
     * @brief Open archive or canonical native directory in a trusted local tree.
     */
    std::variant<Archive, std::filesystem::path> source_;
};

}  // namespace XOS::Rof::Detail

#endif  // NXR_ROF_MOUNT_H
