/**
 * @file section.h
 * @brief Classifies section corners and bounds extensions through rectangular and round bars.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_SECTION_H
#define TS_SOLID_SKETCH_SECTION_H

#include "solid/curve/segment.h"

#include <array>
#include <span>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Four ordered corners of a rectangular cross section.
 */
using SectionBox = std::array<glm::dvec3, 4>;

/**
 * @brief A round bar specified by two axis endpoints and a positive radius.
 */
struct RoundBar {
    /**
     * @brief Start and end of the finite centerline.
     */
    glm::dvec3 start_, end_;

    /**
     * @brief Bar radius in model units.
     */
    double radius_;
};

/**
 * @brief Marks arcs that turn against the winding of the section.
 * @param outline Cyclic borrowed pieces and their controls.
 * @return One inward flag per piece.
 */
[[nodiscard]] std::vector<bool> InsideCornerArcs(std::span<const SketchSegment> outline);

/**
 * @brief Detects an open structural section from its inward turns.
 * @param outline Cyclic borrowed pieces and their controls.
 * @return True for a reentrant fillet or adjacent straight segments turning inward.
 */
[[nodiscard]] bool IsOpenSection(std::span<const SketchSegment> outline) noexcept;

/**
 * @brief Measures the farthest exit of a section through a rectangular bar.
 * @param end Reference end of the member.
 * @param toward Direction of extension.
 * @param sections Borrowed section rectangles at the end.
 * @param box Ordered corners of the bar cross section.
 * @return Signed reach or no value for invalid or parallel geometry.
 */
[[nodiscard]] std::optional<double> ReachThroughBox(
    glm::dvec3                  end,
    glm::dvec3                  toward,
    std::span<const SectionBox> sections,
    const SectionBox&           box) noexcept;

/**
 * @brief Measures the largest exit through the round bars covering the member end.
 * @param end Reference end of the member.
 * @param toward Direction of extension.
 * @param sections Borrowed rectangles bounding the section.
 * @param rounds Borrowed finite bar axes and positive radii.
 * @param most Nonnegative maximum extension.
 * @return Reach clamped to the extension limit or no value for invalid inputs.
 */
[[nodiscard]] std::optional<double> ReachThroughRounds(
    glm::dvec3                  end,
    glm::dvec3                  toward,
    std::span<const SectionBox> sections,
    std::span<const RoundBar>   rounds,
    double                      most) noexcept;

}

#endif
