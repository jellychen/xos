/**
 * @file outline.h
 * @brief Cleans projected strokes in sketch coordinates.
 * @details C++20 adaptation of SolidCore outline operations. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_OUTLINE_H
#define TS_SOLID_SKETCH_OUTLINE_H

#include "arc.h"
#include "outline-spline.h"
#include "solid/curve/projected-conic.h"
#include "solid/curve/projected-ellipse.h"

#include <variant>

namespace XOS::TS::Solid::Outline {

/**
 * @brief Counterclockwise arc with exact endpoints retained through snapping.
 */
struct Arc {
    /**
     * @brief Circle center and directed endpoints in sketch units.
     */
    glm::dvec2 center_, start_, end_;
};

/**
 * @brief One planar outline element before visibility and rasterization.
 */
using Piece = std::
    variant<glm::dvec2, PlanarLine, SketchCircle, Arc, ProjectedConic, ProjectedEllipse, Spline>;

/**
 * @brief Simplifies a projected stretch, splitting eligible quadratic nets and omitting points.
 * @param pieces Projected geometry in traversal order.
 * @return Reduced segments, preserving unsplittable nets.
 */
[[nodiscard]] std::vector<Piece> TidyStretch(std::vector<Piece> pieces);

/**
 * @brief Simplifies a silhouette without expanding nets or dropping points.
 * @param pieces Projected geometry in traversal order.
 * @return Simplified geometry with adjacent circular arcs joined.
 */
[[nodiscard]] std::vector<Piece> TidySilhouette(std::vector<Piece> pieces);

/**
 * @brief Tests proximity using the outline chord tolerances.
 * @param piece Primitive to inspect.
 * @param point Query in sketch units.
 * @param tolerance Absolute distance allowance.
 * @return False for points and splines, otherwise the outline proximity test.
 */
[[nodiscard]] bool Near(const Piece& piece, glm::dvec2 point, double tolerance) noexcept;

/**
 * @brief Snaps open endpoints to the first previously accepted endpoint within the gap.
 * @param pieces Geometry updated in traversal order.
 * @param gap Maximum distance in sketch units.
 */
void MeetAtSharedEnds(std::span<Piece> pieces, double gap);

/**
 * @brief Unites collinear intervals and removes repeated curved pieces.
 * @param pieces Input collection in priority order.
 * @param tolerance Linear tolerance in sketch units.
 * @return Merged lines followed by the retained nonline primitives.
 */
[[nodiscard]] std::vector<Piece> DropCoincident(std::vector<Piece> pieces, double tolerance);

/**
 * @brief Locates lines bridging the interiors of two distinct open pieces.
 * @param pieces Collection of three to 512 primitives.
 * @param tolerance Finite nonnegative distance allowance.
 * @return Input indices in order or no result for invalid inputs or no matches.
 */
[[nodiscard]] std::optional<std::vector<std::size_t>> InteriorLineIndexes(
    std::span<const Piece> pieces,
    double                 tolerance);
}

#endif
