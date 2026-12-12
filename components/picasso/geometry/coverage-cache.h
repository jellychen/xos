/**
 * @file coverage-cache.h
 * @brief Bounded reuse of exact, paint-independent scan conversions.
 */

#ifndef XOS_PICASSO_GEOMETRY_COVERAGE_CACHE_H
#define XOS_PICASSO_GEOMETRY_COVERAGE_CACHE_H

#include "coverage-cache-entry.h"
#include "coverage-workspace.h"

#include <array>
#include <memory>

namespace XOS::Picasso::Detail {

/**
 * @brief Retains recent coverage and small recurring masks on a single canvas.
 * @details The caller serializes access with the canvas. Only geometry and
 * coverage are retained. Pixel values and blending always come from the current draw.
 */
class CoverageCache {
public:

    /**
     * @brief Test whether recent coverage was reused enough to prepare a solid tile.
     * @param path Original geometry in device coordinates.
     * @param rule Resolved fill rule.
     * @param antialias Sampling mode.
     * @param tolerance Allowed curve deviation in pixels.
     * @return True for repeated small masks with costly coverage replay.
     */
    [[nodiscard]] bool
    Repeated(const Path& path, FillRule rule, Antialias antialias, double tolerance) const noexcept;

    /**
     * @brief Registers a new path, records its second draw and replays matching coverage.
     * @param path Validated nonrectangular path passed by RasterizePath.
     * @param clip Raster bounds with extents representable in sixteen bits.
     * @param rule Winding convention of the input.
     * @param antialias Coverage mode.
     * @param tolerance Cubic approximation tolerance in device pixels.
     * @param data Writer state for this draw.
     * @param writer Function consuming disjoint covered rectangles.
     * @param batch Optional consumer of the entire mask during replay.
     * @throws std::bad_alloc If recording or scanning needs more storage.
     */
    void Rasterize(
        const Path&    path,
        RasterBounds   clip,
        FillRule       rule,
        Antialias      antialias,
        double         tolerance,
        void*          data,
        CoverageWriter writer,
        CoverageBatch  batch);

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
     * @brief Groups short paths by fingerprint, allocating masks only after reuse.
     */
    struct Bucket {
        /**
         * @brief Fixed number of candidates per set, including unrecorded keys.
         */
        static constexpr std::size_t capacity_ = 8;

        /**
         * @brief Storage for exact masks allocated together on the first recurring key.
         */
        using Masks = std::array<CoverageCacheEntry, capacity_>;

        /**
         * @brief Last eight nonzero fingerprints seen in this set, including cold misses.
         */
        std::array<std::uint32_t, capacity_> tags_{};

        /**
         * @brief Optional exact snapshots indexed by the matching fingerprint slot.
         */
        std::unique_ptr<Masks> masks_;

        /**
         * @brief Next victim in insertion order, wrapping at the end of the set.
         */
        std::size_t next_ = 0;
    };

    /**
     * @brief Fixed bucket count limits the secondary cache to 512 mask slots.
     */
    using History = std::array<Bucket, 64>;

    /**
     * @brief Lazily allocated history for short paths displaced from the two recent slots.
     */
    std::unique_ptr<History> history_;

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
