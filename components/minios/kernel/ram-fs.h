/**
 * @file ram-fs.h
 * @brief Flat, RAM-backed file storage for the kernel shell.
 */

#ifndef MINIOS_KERNEL_RAM_FS_H
#define MINIOS_KERNEL_RAM_FS_H

#include "abi/syscall.h"

#include <stddef.h>

struct dirent;

namespace XOS::MiniOS::Detail {

/**
 * @brief Status of a requested RAM filesystem write.
 */
enum class FileWriteResult {
    /**
     * @brief The file now contains the supplied text.
     */
    WRITTEN,

    /**
     * @brief The name is empty, reserved, too long, or contains an invalid character.
     */
    INVALID_NAME,

    /**
     * @brief The content exceeds a page minus its terminating NUL byte.
     */
    TOO_LARGE,

    /**
     * @brief No directory slot or page is available.
     */
    FULL,
};

/**
 * @brief Creates or replaces a text file.
 * @param name NUL-terminated basename of up to 31 bytes without slashes.
 * @param text NUL-terminated content copied into file storage.
 * @return The resulting status. An error leaves the directory and file contents intact.
 */
[[nodiscard]] FileWriteResult WriteFile(const char* name, const char* text) noexcept;

/**
 * @brief Looks up a text file by its case-sensitive name.
 * @param name NUL-terminated name to find.
 * @return Borrowed NUL-terminated text, or null for a missing file. A write or removal
 * of the same file invalidates the borrow.
 */
[[nodiscard]] const char* FindFile(const char* name) noexcept;

/**
 * @brief Deletes a file and returns its storage to the page pool.
 * @param name NUL-terminated name to remove.
 * @return True if the directory contained the file.
 */
[[nodiscard]] bool RemoveFile(const char* name) noexcept;

/**
 * @brief Copies full binary content or moves a name without allocating a replacement page.
 * @param source Existing flat name.
 * @param target Destination name in the same root.
 * @param move True to transfer ownership.
 * @return Status text for the serial console.
 */
[[nodiscard]] const char* CopyRamFile(const char* source, const char* target, bool move) noexcept;

/**
 * @brief Reports the stored byte count including embedded NUL bytes.
 * @return Byte count or -1 for a missing file.
 */
[[nodiscard]] int RamFileSize(const char* name) noexcept;

/**
 * @brief Writes each live file name on a separate console line.
 */
void ListFiles() noexcept;

/**
 * @brief Creates, removes, mounts or detaches a foreground temporary directory.
 * @param call Directory or mount operation.
 * @param path Root-level mount point.
 * @param mode Requested permission bits when creating a directory.
 * @return Zero or negative errno.
 */
[[nodiscard]] int TemporaryDirectory(Abi::Syscall call, const char* path, unsigned mode) noexcept;

struct VfsNode;

#if defined(MINIOS_FOREGROUND_USER)
#if MINIOS_MODULE_symlinks
/**
 * @brief Borrows the target of a resident link without following it.
 * @param name Canonical root-relative name.
 * @param node Optional metadata valid under the foreground syscall gate.
 * @return Literal NUL-terminated bytes or null for any other node.
 */
[[nodiscard]] const char* RamLinkTarget(const char* name, VfsNode* node = nullptr) noexcept;

/**
 * @brief Creates a resident symbolic link without opening its target.
 * @param name Canonical root-relative name with a resolved parent.
 * @param target Literal NUL-terminated text shorter than one page.
 * @return Zero on publication or negative errno without a new directory entry.
 */
[[nodiscard]] int CreateRamLink(const char* name, const char* target) noexcept;
#endif

/**
 * @brief Moves a resident name under the foreground syscall gate.
 * @param source Canonical path relative to the root.
 * @param target Canonical replacement path relative to the root.
 * @param require_directory True for a destination with a trailing slash.
 * @return Zero or negative errno with both names preserved on failure.
 */
[[nodiscard]] int
RenameRamNode(const char* source, const char* target, bool require_directory) noexcept;

/**
 * @brief Finds a visible child using stable table slots as directory positions.
 * @param directory Pinned root or RAM directory node.
 * @param cursor Candidate position advanced past a returned child.
 * @param entry Native output record filled only for a visible child.
 * @return True for a child or false at end of directory.
 */
[[nodiscard]] bool NextRamChild(const VfsNode& directory, size_t& cursor, dirent& entry) noexcept;
#endif

/**
 * @brief Acquires an independently opened file for the kernel VFS.
 */
[[nodiscard]] int
OpenRamNode(const char* name, unsigned flags, VfsNode& node, unsigned mode) noexcept;

/**
 * @brief Detaches a name and defers page reclamation until the final open closes.
 */
[[nodiscard]] int UnlinkRamNode(const char* name) noexcept;

#if defined(MINIOS_FOREGROUND_USER) && MINIOS_MODULE_local_sockets
/**
 * @brief Publishes a new socket inode or looks up a live pathname.
 * @param name Validated root-relative path.
 * @param bind Create a new pinned socket node when true.
 * @return Slot plus two or negative errno.
 */
[[nodiscard]] int RamSocketNode(const char* name, bool bind) noexcept;

/**
 * @brief Drops a binding pin while leaving the pathname until explicit unlink.
 * @param inode Slot identity returned to the binding endpoint.
 */
void ReleaseSocketNode(unsigned inode) noexcept;
#endif

}  // namespace XOS::MiniOS::Detail

#endif
