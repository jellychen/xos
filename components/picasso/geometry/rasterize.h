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

#include <span>

namespace XOS::Picasso::Detail {

class CoverageCache;
struct CoverageWorkspace;
struct CoverageRun;

/**
 * @brief Synchronous consumer of disjoint edge pixels followed by general coverage runs.
 * @details Unlike per-region writers, batch consumers allow arbitrary ordering.
 */
using CoverageBatch = void (*)(
    void*                        data,
    RasterBounds                 clip,
    std::span<const CoverageRun> edges,
    std::span<const CoverageRun> runs);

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
 * @param batch Optional consumer replacing individual writer calls on a cache hit.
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
    CoverageWorkspace* workspace = nullptr,
    CoverageBatch      batch     = nullptr);

/**
 * @brief Scan a validated nonrectangular fill without repeating cache or rectangle dispatch.
 * @param path Borrowed device-space path.
 * @param clip Nonempty visible pixel range.
 * @param rule Resolved winding convention.
 * @param antialias Binary or analytic coverage.
 * @param tolerance Validated flattening tolerance in device pixels.
 * @param data Caller context valid until the last synchronous write.
 * @param writer Receives disjoint covered regions.
 * @param workspace Optional scratch exclusively borrowed for this scan.
 * @throws std::bad_alloc If the scan buffers cannot grow.
 */
void ScanPath(
    const Path&        path,
    RasterBounds       clip,
    FillRule           rule,
    Antialias          antialias,
    double             tolerance,
    void*              data,
    CoverageWriter     writer,
    CoverageWorkspace* workspace);

}

#endif
