/**
 * @file ext4.cc
 * @brief Extent tree traversal for initialized and sparse file blocks.
 */

#include "fs/ext.h"
#include "fs/media.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Descends extent nodes, copying records across sector boundaries.
 * @param bytes Borrowed inode prefix.
 * @param index Logical sector.
 * @param sectors Sectors per block.
 * @param blocks Volume block count.
 * @param sector Resolved sector or zero for a hole.
 * @return False when a record is invalid.
 */
bool ExtentSector(
    const uint8_t* bytes,
    uint32_t       index,
    unsigned       sectors,
    uint32_t       blocks,
    uint32_t&      sector) noexcept {
    const uint32_t logical = index >> __builtin_ctz(sectors);
    const uint8_t* header  = bytes + 40;
    uint32_t       base    = 0;
    unsigned       depth   = Media16(header + 6);
    if (depth > 5) {
        return false;
    }

    for (;;) {
        const unsigned count    = Media16(header + 2);
        const unsigned capacity = base ? (sectors * 512 - 12) / 12 : 4;
        if (Media16(header) != 0xf30a || Media16(header + 6) != depth ||
            count > Media16(header + 4) || Media16(header + 4) > capacity) {
            return false;
        }
        uint8_t selected[12]{};
        bool    found = false;
        for (unsigned i = 0; i < count; ++i) {
            uint8_t        record[12];
            const unsigned start = (i + 1) * 12;
            for (unsigned j = 0; j < 12; ++j) {
                const auto* part = base ? MediaSector(base + (start + j) / 512) : header;
                if (!part) {
                    return false;
                }
                record[j] = part[(start + j) % 512];
            }
            if (Media32(record) > logical) {
                break;
            }
            __builtin_memcpy(selected, record, 12);
            found = true;
        }
        sector = 0;
        if (!found) {
            return !depth;
        }
        if (!depth) {
            const unsigned length = Media16(selected + 4);
            const uint32_t first  = Media32(selected + 8);
            const uint32_t delta  = logical - Media32(selected);
            if (!length || Media16(selected + 6) || !first || first >= blocks) {
                return false;
            }
            if (length > 32768 || delta >= length) {
                return true;
            }
            if (length > blocks - first) {
                return false;
            }
            sector = (first + delta) * sectors + (index & (sectors - 1));
            return true;
        }

        const uint32_t child = Media32(selected + 4);
        if (!child || child >= blocks || Media16(selected + 8)) {
            return false;
        }
        base   = child * sectors;
        header = MediaSector(base);
        if (!header) {
            return false;
        }
        --depth;
    }
}

}  // namespace XOS::MiniOS::Detail
