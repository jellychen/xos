/**
 * @file section-frame.h
 * @brief Samples and orients the open sections of a blend.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_SECTION_FRAME_H
#define TS_SOLID_BLEND_SECTION_FRAME_H

#include "solid/curve/segment.h"

namespace XOS::TS::Solid {

/**
 * @brief Describes one station and its first three geometric constraints along the blend.
 */
struct BlendFrame {
    glm::dvec3 point_, leave_, bend_{}, bend_change_{};
};

/**
 * @brief Distinguishes closed sections from invalid coordinates.
 */
enum class SectionRefusal {
    NONE,
    CLOSED,
    NOT_FINITE
};

/**
 * @brief Samples a polyline at equal arc lengths without changing the supplied leaving vector.
 * @param points Ordered section points.
 * @param leave Direction into the blend.
 * @param stations Sample count from two through 257.
 * @return Station frames or no value for invalid or collapsed sections.
 */
[[nodiscard]] std::optional<std::vector<BlendFrame>>
PointFrames(std::span<const glm::dvec3> points, glm::dvec3 leave, std::size_t stations);

/**
 * @brief Chooses a consistent direction by matching endpoints of consecutive open sections.
 * @param ends Ordered endpoints per section.
 * @param error Optional reason for refusing the sequence.
 * @return One reversal flag per section, absent for closed or invalid input.
 */
[[nodiscard]] std::optional<std::vector<bool>> OpenSectionTurns(
    std::span<const SpatialLine> ends,
    SectionRefusal*              error = nullptr);

}

#endif
