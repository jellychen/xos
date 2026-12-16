/**
 * @file page.h
 * @brief Slotted B+ tree nodes with ascending keys and a backwards-growing slot directory.
 */

#ifndef STRATA_FS_METADATA_PAGE_H
#define STRATA_FS_METADATA_PAGE_H

#include "cursor.h"

#include <array>

namespace XOS::Strata::Detail::Metadata {

/**
 * @brief Borrow or stage exactly one on-disk node. Verify all slots on a cache miss.
 */
struct Page {
    /**
     * @brief CRC, count, level, packed end, reserved bytes, then records and 16-bit offsets.
     */
    std::array<unsigned char, kPageSize> bytes_;

    /**
     * @brief Start building a leaf or the next branch level.
     * @param level Zero for a leaf.
     */
    void Reset(unsigned level) noexcept;

    /**
     * @brief Get the number of populated slots.
     * @return Record count.
     */
    unsigned Count() const noexcept {
        return static_cast<unsigned>(Get(bytes_.data() + 4, 2));
    }

    /**
     * @brief Inspect the distance from the leaves.
     * @return Zero for a leaf.
     */
    unsigned Level() const noexcept {
        return bytes_[6];
    }

    /**
     * @brief Locate a validated record header in this page.
     * @param index Zero-based slot.
     * @return Borrowed key length and value tag.
     */
    const unsigned char* At(unsigned index) const noexcept {
        return bytes_.data() + Get(bytes_.data() + kPageSize - 2 * (index + 1), 2);
    }

    /**
     * @brief Read a validated separator or leaf key.
     * @param index Zero-based slot.
     * @return View valid until this frame is reused.
     */
    View Key(unsigned index) const noexcept {
        const auto* record = At(index);
        return {
            reinterpret_cast<const char*>(record + 4), static_cast<std::size_t>(Get(record, 2))};
    }

    /**
     * @brief Append a row to an ordered node.
     * @param key Nonempty binary key.
     * @param value Payload or eight-byte child reference.
     * @param removed True for a leaf tombstone.
     * @return False if a new node is needed.
     */
    bool Append(View key, View value, bool removed) noexcept;

    /**
     * @brief Complete a node before writing its immutable image.
     * @param number Absolute page number included in the checksum.
     * @return Stored CRC32C.
     */
    unsigned Seal(unsigned number) noexcept;

    /**
     * @brief Validate checksums, cell bounds, ordering and child ranges before access.
     * @param number Expected absolute address.
     * @param run Owning table.
     * @return True for a complete readable page.
     */
    bool Valid(unsigned number, const Run& run) const noexcept;

    /**
     * @brief Locate the first slot at or beyond a key.
     * @param key Requested binary key.
     * @param strict Skip an equal cell when true.
     * @return Slot number or Count().
     */
    unsigned Bound(View key, bool strict) const noexcept;

    /**
     * @brief Copy an immutable leaf cell before another lookup can evict the page.
     * @param cursor Initialized position and owned destination.
     */
    void Copy(Cursor& cursor) const noexcept;
};

}

#endif
