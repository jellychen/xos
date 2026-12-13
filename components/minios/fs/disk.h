/**
 * @file disk.h
 * @brief Alternating, checksummed filesystem snapshots.
 */

#ifndef MINIOS_FS_DISK_H
#define MINIOS_FS_DISK_H

#include "fs/node.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Mounts the newest valid durable copy, when an optional data disk is attached.
 * @param nodes Inode storage initially holding an empty root directory.
 * @param data Destination arena for the packed file payloads.
 * @return Number of occupied arena bytes.
 */
[[nodiscard]] unsigned MountSnapshot(Inode (&nodes)[kInodeCount], FileArena& data) noexcept;

/**
 * @brief Returns the inode count supported by the selected disk format.
 * @return Count including the root inode.
 */
[[nodiscard]] unsigned SnapshotInodeLimit() noexcept;

/**
 * @brief Returns the single-file ceiling of the selected disk format.
 * @return Maximum file size in bytes before considering available arena space.
 */
[[nodiscard]] unsigned SnapshotFileLimit() noexcept;

/**
 * @brief True when sync must also commit a persistent snapshot, including read-only media.
 */
[[nodiscard]] bool HasSnapshotDisk() noexcept;

/**
 * @brief Marks all packed pages stale when file sizes or membership change.
 */
void InvalidateSnapshotLayout() noexcept;

/**
 * @brief Marks an in-place edit against both independent snapshot generations.
 */
void MarkSnapshotWrite(
    const Inode (&nodes)[kInodeCount],
    unsigned inode,
    unsigned offset,
    unsigned size) noexcept;

/**
 * @brief Writes and flushes a new filesystem snapshot.
 * @param nodes Current inode table, including open-but-unlinked inodes to omit.
 * @param data Arena containing the current inode payloads.
 * @return True when committed, or when running without a data disk.
 */
[[nodiscard]] bool CommitSnapshot(
    const Inode (&nodes)[kInodeCount],
    const FileArena& data) noexcept;

/**
 * @brief Locates a committed range without issuing a device request.
 * @param nodes Clean inode table.
 * @param inode Validated linked regular file.
 * @param offset Byte offset within that file.
 * @param length File bytes requested.
 * @param first Output starting sector.
 * @param sectors Output transfer count.
 * @param capacity Available bytes including sector padding.
 * @return Displacement to the first requested byte, or -1 on failure.
 */
[[nodiscard]] int LocateSnapshotWindow(
    const Inode (&nodes)[kInodeCount],
    unsigned  inode,
    unsigned  offset,
    unsigned  length,
    unsigned& first,
    unsigned& sectors,
    unsigned  capacity) noexcept;

/**
 * @brief Reads aligned sectors of a committed packed file into reserved DMA memory.
 * @param nodes Clean inode table.
 * @param inode Validated linked regular file.
 * @param offset Byte offset within that file.
 * @param length File bytes requested.
 * @param storage Exclusive destination sector window.
 * @param capacity Available bytes including sector padding.
 * @return Displacement to the first requested byte, or -1 on failure.
 */
[[nodiscard]] int ReadSnapshotWindow(
    const Inode (&nodes)[kInodeCount],
    unsigned inode,
    unsigned offset,
    unsigned length,
    uint8_t* storage,
    unsigned capacity) noexcept;

#if defined(MINIOS_CONFIGURED) && !MINIOS_MODULE_snapshot
/*
 * Memory-only builds keep the VFS arena and never publish a disk generation.
 * A missing disk window requests the ordinary buffered I/O path.
 */
inline unsigned MountSnapshot(Inode (&)[kInodeCount], FileArena&) noexcept {
    return 0;
}

inline unsigned SnapshotInodeLimit() noexcept {
    return kInodeCount;
}

inline unsigned SnapshotFileLimit() noexcept {
    return kStorageBytes;
}

inline bool HasSnapshotDisk() noexcept {
    return false;
}

inline void InvalidateSnapshotLayout() noexcept {
}

inline void MarkSnapshotWrite(const Inode (&)[kInodeCount], unsigned, unsigned, unsigned) noexcept {
}

inline bool CommitSnapshot(const Inode (&)[kInodeCount], const FileArena&) noexcept {
    return true;
}

inline int LocateSnapshotWindow(
    const Inode (&)[kInodeCount],
    unsigned,
    unsigned,
    unsigned,
    unsigned&,
    unsigned&,
    unsigned) noexcept {
    return -1;
}

inline int ReadSnapshotWindow(
    const Inode (&)[kInodeCount],
    unsigned,
    unsigned,
    unsigned,
    uint8_t*,
    unsigned) noexcept {
    return -1;
}
#endif

}  // namespace XOS::MiniOS::Detail

#endif
