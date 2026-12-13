/**
 * @file shared-name.h
 * @brief Shared memory names scoped to a mount view.
 */

#ifndef MINIOS_FS_SHARED_NAME_H
#define MINIOS_FS_SHARED_NAME_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Maps one linked name to its backing file until unlink.
 */
struct SharedName {
    /**
     * @brief Next name in the mount lookup chain, or null at the tail.
     */
    SharedName* next_;

    /**
     * @brief Mount root that determines visibility of this shared memory name.
     */
    unsigned root_;

    /**
     * @brief Inode retained by this shared memory name.
     */
    unsigned inode_;

    /**
     * @brief NUL-terminated name, including space for the terminator.
     */
    char name_[64];
};

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_FS_SHARED_NAME_H
