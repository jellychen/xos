/**
 * @file planar-contours.h
 * @brief Validated planar contours and cap connectivity shared by Shape and Extrude.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_PLANAR_CONTOURS_H
#define NXR_RENDER_SCENE_PRIMITIVE_PLANAR_CONTOURS_H

#include "../../core/vec2.h"

#include <glm/vec2.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief A counterclockwise boundary followed by clockwise hole loops.
 */
struct PlanarContours {
    /**
     * @brief Concatenated points without redundant closure or collinear points.
     */
    std::vector<glm::dvec2> points_;

    /**
     * @brief Start index of each loop followed by the total point count.
     */
    std::vector<std::uint32_t> starts_;
};

/**
 * @brief Validate and normalize a simple boundary and any disjoint interior holes.
 * @param boundary Outer contour in either winding order.
 * @param holes Optional hole contours in either winding order.
 * @return Double-precision normalized contour points and loop offsets.
 */
[[nodiscard]] PlanarContours LoadContours(
    std::span<const Vec2>              boundary,
    std::span<const std::vector<Vec2>> holes);

/**
 * @brief Triangulate the filled area without covering any holes.
 * @param contours Normalized outer and hole polygons.
 * @return Counterclockwise triangles indexing the concatenated points.
 */
[[nodiscard]] std::vector<std::uint32_t> TriangulateContours(const PlanarContours& contours);

}  // namespace XOS::Nerion::Detail
#endif
