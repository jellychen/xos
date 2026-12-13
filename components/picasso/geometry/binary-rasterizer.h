/**
 * @file binary-rasterizer.h
 * @brief Binary path coverage on a fixed subpixel grid.
 */

#ifndef XOS_PICASSO_GEOMETRY_BINARY_RASTERIZER_H
#define XOS_PICASSO_GEOMETRY_BINARY_RASTERIZER_H

#include "rasterize.h"

namespace XOS::Picasso::Detail {

/**
 * @brief Test whether integer translations preserve all binary curve samples.
 * @param path Unclipped path used when building the cached spans.
 * @param tolerance Requested curve tolerance in device pixels.
 * @return True for exact grid controls and cuts, provided the translated hull
 * remains visible and neither displacement exceeds 32768 pixels in magnitude.
 */
[[nodiscard]] bool CanTranslateBinary(const Path& path, double tolerance) noexcept;

/**
 * @brief Emits full-coverage runs for the selected path interior.
 * @param path Geometry in raster coordinates.
 * @param clip Visible integer bounds.
 * @param rule Fill rule of the path.
 * @param tolerance Cubic flattening tolerance.
 * @param data State passed to the run writer.
 * @param writer Consumer of nonoverlapping pixel regions.
 * @param workspace Optional edge storage borrowed from the drawing canvas.
 * @throws std::bad_alloc If scanline storage cannot grow.
 */
void RasterizeBinary(
    const Path&        path,
    RasterBounds       clip,
    FillRule           rule,
    double             tolerance,
    void*              data,
    CoverageWriter     writer,
    CoverageWorkspace* workspace);

}

#endif
