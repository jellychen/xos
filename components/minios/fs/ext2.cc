/**
 * @file ext2.cc
 * @brief Classic inode block addressing for directly mapped and indirect files.
 */

#include "fs/ext.h"
#include "fs/media.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Follows up to three levels of block pointers without recursion.
 * @param bytes Inode prefix containing fifteen little-endian pointers.
 * @param index File-relative sector number.
 * @param sectors Sectors per block.
 * @param blocks Number of blocks in the volume.
 * @param sector Output sector or zero for a sparse allocation.
 * @return False if a pointer is invalid or an I/O operation fails.
 */
bool IndirectSector(
    const uint8_t* bytes,
    uint32_t       index,
    unsigned       sectors,
    uint32_t       blocks,
    uint32_t&      sector) noexcept {
    const unsigned shift   = __builtin_ctz(sectors);
    const unsigned bits    = shift + 7;
    uint32_t       logical = index >> shift;
    unsigned       slot    = logical;
    unsigned       levels  = 0;
    if (logical >= 12) {
        logical -= 12;
        levels = 1;
        while (levels < 3 && logical >= (1u << (levels * bits))) {
            logical -= 1u << (levels * bits);
            ++levels;
        }
        if (logical >> (levels * bits)) {
            return false;
        }
        slot = 11 + levels;
    }

    uint32_t block = Media32(bytes + 40 + slot * 4);
    while (levels && block) {
        if (block >= blocks) {
            return false;
        }
        const unsigned pointer = (logical >> (--levels * bits)) & ((1u << bits) - 1);
        const auto*    table   = MediaSector(block * sectors + pointer / 128);
        if (!table) {
            return false;
        }
        block = Media32(table + pointer % 128 * 4);
    }
    if (block >= blocks) {
        return false;
    }
    sector = block ? block * sectors + (index & (sectors - 1)) : 0;
    return true;
}

}  // namespace XOS::MiniOS::Detail
