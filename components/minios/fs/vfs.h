/**
 * @file vfs.h
 * @brief File operations over resident files and immutable system image extents.
 */
#ifndef MINIOS_FS_VFS_H
#define MINIOS_FS_VFS_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/** @brief An open backend object. Its owner closes it after the last descriptor alias. */
struct VfsNode {
    /** @brief Backend identity retained until close. */
    const void* object_;
    /** @brief Current extent length, including changes through other opens. */
    size_t (*size_)(const void*) noexcept;
    /** @brief Resident contents, borrowed until the next mutation. */
    const void* (*data_)(const void*) noexcept;
    /** @brief Optional positioned writer. A null operation denotes a read-only mount. */
    intptr_t (*write_)(const void*, size_t, const void*, size_t) noexcept;
    /** @brief Optional release of the backend reference. */
    void (*close_)(const void*) noexcept;
};

/** @brief Opens an absolute path on the foreground root or the immutable /bin mount. */
[[nodiscard]] int OpenVfs(const char* path, unsigned flags, VfsNode& node) noexcept;

/** @brief Removes an entry while preserving outstanding open descriptions. */
[[nodiscard]] int UnlinkVfs(const char* path) noexcept;

}  // namespace XOS::MiniOS::Detail
#endif
