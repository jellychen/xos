/**
 * @file volume.h
 * @brief Packed file-backed volumes sharing the VFS inode and data arenas.
 */

#ifndef MINIOS_FS_VOLUME_H
#define MINIOS_FS_VOLUME_H

#include "fs/node.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Measures the serialized form of a mounted tree.
 * @param root Covered directory inode.
 * @param nodes Current VFS table.
 * @return Bytes required including the format and integrity header.
 */
[[nodiscard]] unsigned VolumeBytes(unsigned root, const Inode (&nodes)[kInodeCount]) noexcept;

/**
 * @brief Writes linked members into a disjoint backing file of exactly VolumeBytes bytes.
 * @param root Covered directory inode.
 * @param nodes Current VFS table.
 * @param data Current payload arena.
 * @param output Exclusive backing extent.
 */
void EncodeVolume(
    unsigned root,
    const Inode (&nodes)[kInodeCount],
    const FileArena& data,
    uint8_t*         output) noexcept;

/**
 * @brief Validates a whole tree before publishing any remapped inode.
 * @param root Empty destination directory.
 * @param source Backing file index.
 * @param nodes Shared VFS table.
 * @param limit Number of usable inode slots.
 * @param data Packed file arena.
 * @param used Occupied bytes, advanced only on success.
 * @return Zero on success or negative errno with no visible changes.
 */
[[nodiscard]] int DecodeVolume(
    unsigned root,
    unsigned source,
    Inode (&nodes)[kInodeCount],
    unsigned   limit,
    FileArena& data,
    unsigned&  used) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
