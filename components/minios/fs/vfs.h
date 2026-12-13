/**
 * @file vfs.h
 * @brief File operations over resident files and immutable system image extents.
 */

#ifndef MINIOS_FS_VFS_H
#define MINIOS_FS_VFS_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief An open backend object. Its owner closes it after the last descriptor alias.
 */
struct VfsNode {
    /**
     * @brief Backend identity retained until close.
     */
    const void* object_;

    /**
     * @brief Current extent length, including changes through other opens.
     */
    size_t (*size_)(const void*) noexcept;

    /**
     * @brief Resident contents, borrowed until the next mutation.
     */
    const void* (*data_)(const void*) noexcept;

    /**
     * @brief Optional positioned writer. A null operation denotes a read-only mount.
     */
    intptr_t (*write_)(const void*, size_t, const void*, size_t) noexcept;

    /**
     * @brief Optional release of the backend reference.
     */
    void (*close_)(const void*) noexcept;

    /**
     * @brief Resizes the underlying file without touching any open handle's cursor.
     */
    int (*resize_)(const void*, size_t) noexcept = nullptr;

    /**
     * @brief Stable slot within the volume for the lifetime of this reference.
     */
    unsigned inode_ = 0;

    /**
     * @brief Root, system image or temporary volume identifier.
     */
    unsigned device_ = 1;

    /**
     * @brief File type and permission bits recorded at creation.
     */
    unsigned mode_ = 0;

    /**
     * @brief Live RAM name whose first byte is cleared on unlink.
     */
    const char* link_ = nullptr;

    /**
     * @brief Pinned directory basename, empty for root and null for regular files.
     */
    const char* directory_ = nullptr;
};

/**
 * @brief Opens an absolute path on the foreground root or the immutable /bin mount.
 */
[[nodiscard]] int
OpenVfs(const char* path, unsigned flags, VfsNode& node, unsigned mode = 0) noexcept;

/**
 * @brief Removes an entry while preserving outstanding open descriptions.
 */
[[nodiscard]] int UnlinkVfs(const char* path) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
