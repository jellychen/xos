/**
 * @file tube-cap.h
 * @brief Describes one disk or annular closure and its optional roundover.
 */

#ifndef TS_LATHE_TUBE_CAP_H
#define TS_LATHE_TUBE_CAP_H

#include "tube-frame.h"

#include <cstdint>

namespace XOS::TS::Lathe::Detail {

/**
 * @brief Counts and emits a meridian of a rounded or flat tube end.
 */
struct TubeCap {
    /**
     * @brief Path frame for the plane at which the cap starts.
     */
    size_t row_;

    /**
     * @brief First vertex of the existing base ring.
     */
    uint32_t ring_;

    /**
     * @brief First inner vertex or UINT32_MAX for a disk.
     */
    uint32_t bore_;

    /**
     * @brief True for a cap pointing opposite the path tangent.
     */
    bool reverse_;

    /**
     * @brief Fraction of available radial space to round.
     */
    float amount_;

    /**
     * @brief Steps on each quarter arc.
     */
    size_t steps_;

    /**
     * @brief Base radius multiplier for the bottom of a blind bore.
     */
    float scale_ = 1;

    /**
     * @brief Counts rings between existing boundaries, excluding the single pole.
     * @return Number of new complete rings required for this cap.
     */
    [[nodiscard]] size_t Rings() const noexcept {
        return amount_ > 0 ? steps_ * (1 + (bore_ != UINT32_MAX)) - (amount_ == 1) : 0;
    }

    /**
     * @brief Writes the roundover, then the final disk or annular band.
     * @param soup Preallocated mesh with finished wall rings.
     * @param frame Oriented section at the end of the wall.
     * @param section Cross section in the normal plane.
     * @param ratio Normalized bore radius.
     * @param vertex Next available position index.
     * @param quad Next available four-corner block.
     * @param disk Next available three-corner block.
     */
    void Emit(
        Soup&                      soup,
        const TubeFrame&           frame,
        std::span<const glm::vec2> section,
        double                     ratio,
        size_t&                    vertex,
        size_t&                    quad,
        size_t&                    disk) const;
};

}

#endif
