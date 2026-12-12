/**
 * @file coverage-cache.h
 * @brief Bounded reuse of exact, paint-independent scan conversions.
 */

#ifndef XOS_PICASSO_GEOMETRY_COVERAGE_CACHE_H
#define XOS_PICASSO_GEOMETRY_COVERAGE_CACHE_H

#include "coverage-cache-entry.h"
#include "coverage-workspace.h"

#include <array>

namespace XOS::Picasso::Detail {

/**
 * @brief Keeps the last two eligible rasterized paths for a single canvas.
 * @details The caller serializes access with the canvas. Only geometry and
 * coverage are retained. Pixel values and blending always come from the current draw.
 */
class CoverageCache {
public:

    /**
     * @brief Registers a new path, records its second draw and replays matching coverage.
     * @param path Device-space path with validated source coordinates.
     * @param clip Raster bounds with extents representable in sixteen bits.
     * @param rule Winding convention of the input.
     * @param antialias Coverage mode.
     * @param tolerance Cubic approximation tolerance in device pixels.
     * @param data Writer state for this draw.
     * @param writer Function consuming disjoint covered rectangles.
     */
    void Rasterize(
        const Path&    path,
        RasterBounds   clip,
        FillRule       rule,
        Antialias      antialias,
        double         tolerance,
        void*          data,
        CoverageWriter writer);

    /**
     * @brief Reuses coverage across integral path translations and integer clips.
     * @param path Geometry before translation.
     * @param device Visible pixel bounds of the target.
     * @param xOffset Signed horizontal pixel translation.
     * @param yOffset Signed vertical pixel translation.
     * @param rule Interior fill convention.
     * @param antialias Coverage mode.
     * @param tolerance Maximum allowed curve approximation error.
     * @param data State for the destination coverage writer.
     * @param writer Function receiving clipped device regions.
     * @return True if handled, including invisible geometry, or false for a normal draw.
     */
    [[nodiscard]] bool RasterizeTranslated(
        const Path&    path,
        RasterBounds   device,
        int            xOffset,
        int            yOffset,
        FillRule       rule,
        Antialias      antialias,
        double         tolerance,
        void*          data,
        CoverageWriter writer);

private:

    /**
     * @brief Bounded storage for two command snapshots and their coverage runs.
     */
    std::array<CoverageCacheEntry, 2> entries_;

    /**
     * @brief Reused scanline storage for uncached draws within the per-canvas width limit.
     */
    CoverageWorkspace workspace_;

    /**
     * @brief Index of the most recently used cache entry.
     */
    std::size_t recent_ = 0;
};

}

#endif
