/**
 * @file file-system.h
 * @brief Path resolution and per-process filesystem descriptors.
 */

#ifndef MINIOS_FS_FILE_SYSTEM_H
#define MINIOS_FS_FILE_SYSTEM_H

#include "abi/file.h"
#include "abi/syscall.h"
#include "fs/rom.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Initializes root and mounts its optional backing volume.
 */
void InitializeFileSystem() noexcept;

/** @brief Commits pending filesystem changes before fsync or a power transition. */
[[nodiscard]] int SyncFileSystem() noexcept;

/**
 * @brief Performs a filesystem syscall, including checked user-buffer access.
 * @param process Current process resource owner.
 * @param call Requested syscall.
 * @param args Saved argument registers.
 * @return Signed syscall result.
 */
[[nodiscard]] int64_t
DispatchFile(Process& process, Abi::Syscall call, const uint64_t* args) noexcept;

/**
 * @brief Maps a readable file using the shared inode cache.
 * @param process Caller with a validated file descriptor.
 * @param fd Open file descriptor.
 * @param offset Page-aligned file byte offset.
 * @param pages Reserved virtual page count.
 * @param access Requested read or read-write access.
 * @return User address or negative errno.
 */
[[nodiscard]] int64_t MapSharedFile(Process& process, unsigned fd, size_t offset,
                                   size_t pages, MemoryAccess access) noexcept;

/**
 * @brief Borrows readable regular-file bytes for a private mapping.
 * @param process Owner of the descriptor.
 * @param fd File descriptor number.
 * @param bytes Borrowed contents. Copy before mutating the file arena or returning to user mode.
 * @param size Readable extent in bytes.
 * @return Zero or a negated ABI error.
 */
[[nodiscard]] int
GetFileMapping(const Process& process, uint64_t fd, const uint8_t*& bytes, size_t& size) noexcept;

/**
 * @brief Opens a regular executable through filesystem path resolution.
 * @param origin Starting directory inode for relative paths.
 * @param path NUL-terminated executable path.
 * @param executable Borrowed view for synchronous ELF loading before file mutations.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int FindExecutable(unsigned origin, const char* path, RomFile& executable) noexcept;

/**
 * @brief Opens a checked kernel pathname for spawn file actions.
 * @param process Owning process.
 * @param path Kernel pathname buffer.
 * @param flags POSIX open flags.
 * @param mode Creation permission bits.
 * @return New descriptor or a negative error.
 */
[[nodiscard]] int
OpenForProcess(Process& process, const char* path, unsigned flags, unsigned mode) noexcept;

/**
 * @brief Gets internal metadata for a user pathname.
 * @param process Caller and path memory owner.
 * @param directory Origin descriptor or AT_FDCWD.
 * @param address User pathname pointer.
 * @param flags Supported AT_* flags.
 * @param output Result metadata.
 * @return Zero or negated ABI error.
 */
[[nodiscard]] int InspectPath(
    Process&       process,
    uint64_t       directory,
    uintptr_t      address,
    unsigned       flags,
    Abi::FileInfo& output) noexcept;

/**
 * @brief Gets internal metadata for an open descriptor.
 * @param process Owner of the descriptor.
 * @param fd Open descriptor number.
 * @param output Result metadata.
 * @return Zero or negated ABI error.
 */
[[nodiscard]] int InspectDescriptor(Process& process, uint64_t fd, Abi::FileInfo& output) noexcept;

/**
 * @brief Reads directory entries in the AArch64 Linux dirent64 ABI.
 * @param process Descriptor and output owner.
 * @param fd Open directory descriptor.
 * @param address User destination.
 * @param capacity Byte count available at address.
 * @return Bytes written, EOF, or a negative error.
 */
[[nodiscard]] int64_t
ReadLinuxDirectory(Process& process, uint64_t fd, uintptr_t address, size_t capacity) noexcept;

/** @brief Stable identity retained by an open file across rename and unlink. */
unsigned FileInode(const OpenDescription& file) noexcept;

/** @brief Unread bytes from the current file offset. */
size_t FileRemaining(const OpenDescription& file) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
