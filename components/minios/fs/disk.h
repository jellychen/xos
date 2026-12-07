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
 */
void MountSnapshot(Inode (&nodes)[kInodeCount]) noexcept;

/**
 * @brief Writes and flushes a new filesystem snapshot.
 * @param nodes Current inode table, including open-but-unlinked inodes to omit.
 * @return True when committed, or when running without a data disk.
 */
[[nodiscard]] bool CommitSnapshot(const Inode (&nodes)[kInodeCount]) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
