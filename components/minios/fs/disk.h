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
 * @brief Writes and flushes a new filesystem snapshot.
 * @param nodes Current inode table, including open-but-unlinked inodes to omit.
 * @param data Arena containing the current inode payloads.
 * @return True when committed, or when running without a data disk.
 */
[[nodiscard]] bool CommitSnapshot(
    const Inode (&nodes)[kInodeCount],
    const FileArena& data) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
