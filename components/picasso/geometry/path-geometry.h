/**
 * @file path-geometry.h
 * @brief Shared geometry evaluator for native fill and boolean operations.
 */

#ifndef XOS_PICASSO_GEOMETRY_PATH_GEOMETRY_H
#define XOS_PICASSO_GEOMETRY_PATH_GEOMETRY_H

#include "contour.h"
#include "path-operation.h"
#include "raster-bounds.h"
#include "trapezoid.h"

#include <optional>
#include <span>
#include <vector>

namespace XOS::Picasso::Detail {

struct CoverageWorkspace;

/**
 * @brief Tests membership in a binary path operation.
 * @param first Whether the point belongs to the first interior.
 * @param second Whether the point belongs to the second interior.
 * @param operation Set operation to apply.
 * @return Whether the point belongs to the result.
 */
[[nodiscard]] constexpr bool
IncludesPathRegion(bool first, bool second, PathOperation operation) noexcept {
    switch (operation) {
    case PathOperation::UNION:              return first || second;
    case PathOperation::INTERSECTION:       return first && second;
    case PathOperation::DIFFERENCE:         return first && !second;
    case PathOperation::XOR:                return first != second;
    case PathOperation::REVERSE_DIFFERENCE: return second && !first;
    }
    return false;
}

/**
 * @brief Resolve a transient drawing outline, including degenerate stroke intersections.
 * @param first Filled drawing geometry.
 * @param second Stroke outline or clipping path in the same coordinate system.
 * @param operation Union for strokes or intersection for clips.
 * @param firstRule Fill convention of the drawing geometry.
 * @param secondRule Fill convention of the stroke or clip.
 * @param tolerance Maximum curve error for the winding sweep.
 * @return A filled outline for rasterization, with its own resolved fill rule.
 */
[[nodiscard]] Path ResolveDrawPath(
    const Path&   first,
    const Path&   second,
    PathOperation operation,
    FillRule      firstRule,
    FillRule      secondRule,
    double        tolerance);

/**
 * @brief Reconstructs the perimeter of nonoverlapping banded trapezoids.
 * @param spans Intervals in ascending band order.
 * @return Closed winding contours with shared edges removed.
 */
[[nodiscard]] Path BoundaryPath(std::span<const Trapezoid> spans);

/**
 * @brief Recognizes a single axis-aligned rectangular contour.
 * @param path Geometry to inspect.
 * @return Exact edges in a one-band trapezoid, or no value for general paths.
 */
[[nodiscard]] std::optional<Trapezoid> FindPathRectangle(const Path& path) noexcept;

/**
 * @brief Bounds all endpoints and control points with signed, outward-rounded coordinates.
 * @param path Source geometry.
 * @return Integer hull, or empty bounds for no points.
 */
[[nodiscard]] RasterBounds PathControlHull(const Path& path) noexcept;

/**
 * @brief Splits the filled interior at vertices and edge crossings.
 * @param first First operand in path units.
 * @param second Second operand, or null for a single-path fill.
 * @param operation Set predicate applied to the interiors.
 * @param firstRule Interior rule for the first operand.
 * @param secondRule Interior rule for the second operand.
 * @param tolerance Cubic flattening tolerance in path units, at least 1/65536.
 * @param workspace Optional canvas storage for a single-operand fill.
 * @param alignCoverage Reserve part of the curve tolerance for CPU antialiasing in device space.
 * @return Nonoverlapping filled trapezoids ordered by increasing top coordinate.
 */
[[nodiscard]] std::vector<Trapezoid> Tessellate(
    const Path&        first,
    const Path*        second,
    PathOperation      operation,
    FillRule           firstRule,
    FillRule           secondRule,
    double             tolerance,
    CoverageWorkspace* workspace     = nullptr,
    bool               alignCoverage = false);

}

#endif
