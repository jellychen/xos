/**
 * @file layout.h
 * @brief Bounded root-resident placement of metadata within a dense LOG payload stream.
 */

#ifndef STRATA_FS_METADATA_LAYOUT_H
#define STRATA_FS_METADATA_LAYOUT_H

#include "../database/record.h"

#include <array>

namespace XOS::Strata::Detail::Metadata {

/**
 * @brief Map two increasing logical streams without moving existing live bytes.
 * @details Each entry counts the content bytes before one metadata extent. Logical
 * metadata boundaries are deterministic. Zero entries select the M3 fixed stripes.
 */
struct Layout {
    /**
     * @brief The first four extents hold 128 KiB each, followed by geometric growth.
     * The last boundary is 32 TiB and the complete table fits in half a root sector.
     */
    static constexpr Number   unit_    = 1LL << 20;
    static constexpr Number   initial_ = 1LL << 17;
    static constexpr unsigned limit_   = 184;

    /**
     * @brief End of the first count metadata extents, excluding the host header.
     * @param count Number of assigned metadata extents.
     * @return Logical byte limit of their union.
     */
    [[nodiscard]] static constexpr Number Boundary(unsigned count) noexcept {
        if (count <= 4) {
            return count * initial_;
        }
        if (count < 8) {
            return initial_ << (count - 2);
        }
        return count < 16 ? count * unit_ : ((8 + count % 8) * unit_) << (count / 8 - 1);
    }

    /**
     * @brief Decode and validate one checksum-protected placement table.
     * @param bytes Beginning of the extent entries.
     * @param count Number of entries in this root.
     * @return True if the table defines a valid nonoverlapping partition.
     */
    [[nodiscard]] bool Decode(const unsigned char* bytes, unsigned count) noexcept;

    /**
     * @brief Serialize only initialized entries into the root's reserved space.
     * @param bytes Start of the extent area in a zeroed half sector.
     */
    void Encode(unsigned char* bytes) const noexcept;

    /**
     * @brief Add metadata capacity beyond every previously written payload.
     * @param end Exclusive end of the pending metadata write.
     * @param content Highest content end protected by this transaction and prior roots.
     */
    void Grow(Number end, Number content) noexcept;

    /**
     * @brief Locate a byte and limit a request to its physically contiguous prefix.
     * @param metadata Select the index stream.
     * @param offset Valid byte position in the chosen stream.
     * @param length Maximum transfer size, reduced at a discontinuity.
     * @return Physical position after the outer header, or minus one when unmapped.
     */
    [[nodiscard]] Number Locate(bool metadata, Number offset, Number& length) const noexcept;

    /**
     * @brief Count metadata bytes physically present, excluding an incomplete suffix.
     * @param bytes File size after subtracting the common header.
     * @return Upper bound on the logical end of an unpublished WAL suffix.
     */
    [[nodiscard]] Number Available(Number bytes) const noexcept;

    /**
     * @brief Content positions in nondecreasing order, active count and persisted codec.
     */
    std::array<Number, limit_> stops_{};
    unsigned                   count_ = 0;
    bool                       zstd_  = false;
};

}

#endif
