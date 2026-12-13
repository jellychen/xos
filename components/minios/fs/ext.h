/**
 * @file ext.h
 * @brief Mapping operations selected by the on-disk inode layout.
 */

#ifndef MINIOS_FS_EXT_H
#define MINIOS_FS_EXT_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Maps a sector using the ext2 inode block pointer tree.
 */
[[nodiscard]] bool IndirectSector(
    const uint8_t* bytes,
    uint32_t       index,
    unsigned       sectors,
    uint32_t       blocks,
    uint32_t&      sector) noexcept;

/**
 * @brief Maps a sector using the ext4 extent tree.
 */
[[nodiscard]] bool ExtentSector(
    const uint8_t* bytes,
    uint32_t       index,
    unsigned       sectors,
    uint32_t       blocks,
    uint32_t&      sector) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
