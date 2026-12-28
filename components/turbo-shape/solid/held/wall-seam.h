/**
 * @file wall-seam.h
 * @brief Shares interior seam positions without merging independent normals or UVs.
 */

#ifndef TS_SOLID_HELD_WALL_SEAM_H
#define TS_SOLID_HELD_WALL_SEAM_H

#include <cstdint>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Captures a seam's first interior sample for a sequence with the same parameter grid.
 */
struct WallSeam {
    using Index = std::uint32_t;

    /**
     * @brief First sample, memory stride and number of interior points.
     */
    Index first_ = UINT32_MAX, stride_ = 0, count_ = 0;

    /**
     * @brief Reuses the position while keeping this face's own normal and UV.
     * @param id Candidate attribute index.
     * @param slot Zero-based interior sample number.
     * @param stride Step between successive samples on this edge.
     * @param count Number of interior samples.
     * @return First matching attribute or UINT32_MAX if parameter grids disagree.
     */
    Index Weld(Index id, Index slot, Index stride, Index count) noexcept {
        if (first_ == UINT32_MAX) {
            first_  = id;
            stride_ = stride;
            count_  = count;
        }
        return count_ == count ? first_ + stride_ * slot : UINT32_MAX;
    }
};

}

#endif
