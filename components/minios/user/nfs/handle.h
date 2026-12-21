/**
 * @file handle.h
 * @brief Session-scoped NFS file identities pinned by open descriptions.
 */

#ifndef MINIOS_USER_NFS_HANDLE_H
#define MINIOS_USER_NFS_HANDLE_H

#include "fs/node.h"

#include <stdint.h>

namespace XOS::MiniOS::User::Nfs {

/**
 * @brief One live inode under the export. Only the serialized RPC loop mutates this table.
 */
struct Handle {
    /**
     * @brief Opaque identifier refreshed whenever a slot is reused.
     */
    uint8_t token_[16];

    /**
     * @brief Open descriptor plus one, zero when the slot is free.
     */
    int descriptor_;

    /**
     * @brief Containing directory, null for the pinned root only.
     */
    Handle* parent_;

    /**
     * @brief Single local component, never an arbitrary client path.
     */
    char name_[Detail::kNameBytes];

    /**
     * @brief Returns the pinned descriptor.
     */
    [[nodiscard]] int Fd() const noexcept {
        return descriptor_ - 1;
    }
};

}  // namespace XOS::MiniOS::User::Nfs

#endif
