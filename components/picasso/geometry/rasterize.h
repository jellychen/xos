/**
 * @file rasterize.h
 * @brief Enumerates nonzero, constant-coverage pixel regions.
 */

#ifndef XOS_PICASSO_GEOMETRY_RASTERIZE_H
#define XOS_PICASSO_GEOMETRY_RASTERIZE_H

#include "antialias.h"
#include "fill-rule.h"
#include "path.h"
#include "raster-bounds.h"
#include "rect.h"

namespace XOS::Picasso::Detail {

class CoverageCache;
struct CoverageWorkspace;

/**
 * @brief Callback receiving disjoint pixel regions under constant geometric coverage.
 */
using CoverageWriter = void (*)(void* data, RasterBounds region, unsigned coverage);

/**
 * @brief Emits continuous rectangle coverage without allocating scanline buffers.
 * @param rect Rectangle in device coordinates.
 * @param clip Pixel bounds of the raster target.
 * @param antialias Coverage sampling mode.
 * @param data User data forwarded to the writer.
 * @param writer Callback that consumes a visible region.
 * @throws std::invalid_argument If a corner is outside the supported geometry domain.
 */
void RasterizeRectangle(
    Rect           rect,
    RasterBounds   clip,
    Antialias      antialias,
    void*          data,
    CoverageWriter writer);

/**
 * @brief Emits coverage for the filled interior of a path.
 * @param path Geometry in device coordinates.
 * @param clip Pixel bounds of the raster target.
 * @param rule Interior rule for overlapping or intersecting contours.
 * @param antialias Coverage sampling mode.
 * @param tolerance Maximum cubic control deviation in device units.
 * @param data User data forwarded to the writer.
 * @param writer Callback that consumes a visible region.
 * @param cache Optional exact coverage cache owned by the canvas.
 * @param workspace Optional reusable scanline storage for uncached coverage.
 */
void RasterizePath(
    const Path&        path,
    RasterBounds       clip,
    FillRule           rule,
    Antialias          antialias,
    double             tolerance,
    void*              data,
    CoverageWriter     writer,
    CoverageCache*     cache     = nullptr,
    CoverageWorkspace* workspace = nullptr);

}

#endif
