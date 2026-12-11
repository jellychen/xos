/**
 * @file polygon-groups.h
 * @brief Local analytic rasterization of small, pixel-disjoint contour groups.
 */

#ifndef XOS_PICASSO_GEOMETRY_POLYGON_GROUPS_H
#define XOS_PICASSO_GEOMETRY_POLYGON_GROUPS_H

#include "rasterize.h"

#include <cstdint>
#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Largest side of a compact coverage tile in pixels.
 */
inline constexpr int kPolygonTileSize = 32;

/**
 * @brief Integrates a small simple polygon directly from its signed boundary.
 * @param vertices Boundary vertices in traversal order.
 * @param bounds Clipped pixel bounds.
 * @param mask Tightly packed destination tile.
 * @return True if the contour is simple and compact and all bytes are unambiguous.
 */
[[nodiscard]] bool TrySimpleMask(
    std::span<const PathCommand> vertices,
    RasterBounds                 bounds,
    std::span<std::uint8_t>      mask);

/**
 * @brief Calculates a compact tile with one analytic coverage byte per pixel.
 * @param spans Interior trapezoids in ascending band order.
 * @param bounds Visible tile of at most kPolygonTileSize pixels on each axis.
 * @param mask Row-major destination sized to the tile.
 * @return False if a coverage byte is near a rounding boundary.
 */
[[nodiscard]] bool MakePolygonMask(
    std::span<const Trapezoid> spans,
    RasterBounds               bounds,
    std::span<std::uint8_t>    mask);

/**
 * @brief Rasterizes small closed polygons in groups that share no covered pixels.
 * @param path Device-space geometry, typically the outline of a dashed stroke.
 * @param clip Visible raster bounds.
 * @param rule Interior rule to apply across every contour sharing a pixel.
 * @param tolerance Maximum deviation for the general winding tessellator.
 * @param data Context forwarded to the coverage writer.
 * @param writer Receives disjoint nonzero coverage after all groups succeed.
 * @return False before invoking the writer if the global sweep is needed.
 */
[[nodiscard]] bool TryPolygonGroups(
    const Path&    path,
    RasterBounds   clip,
    FillRule       rule,
    double         tolerance,
    void*          data,
    CoverageWriter writer);

}

#endif
