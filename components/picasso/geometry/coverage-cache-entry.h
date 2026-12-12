/**
 * @file coverage-cache-entry.h
 * @brief Geometry snapshot and exact coverage data retained by one cache slot.
 */

#ifndef XOS_PICASSO_GEOMETRY_COVERAGE_CACHE_ENTRY_H
#define XOS_PICASSO_GEOMETRY_COVERAGE_CACHE_ENTRY_H

#include "rasterize.h"

#include <cstdint>
#include <vector>

namespace XOS::Picasso::Detail {

/**
 * @brief Compact record of one covered rectangle and its quantized coverage.
 */
struct CoverageRun {
    /**
     * @brief Inclusive left column of this coverage run.
     */
    std::uint16_t left_;

    /**
     * @brief Inclusive top row of this coverage run.
     */
    std::uint16_t top_;

    /**
     * @brief Exclusive right column of this coverage run.
     */
    std::uint16_t right_;

    /**
     * @brief Exclusive bottom row of this coverage run.
     */
    std::uint16_t bottom_;

    /**
     * @brief Exact coverage byte produced by scan conversion.
     */
    std::uint8_t coverage_;
};

/**
 * @brief Retains a command snapshot and one replay plan.
 */
class CoverageCacheEntry {
public:

    /**
     * @brief Owned command snapshot used to validate geometry on a cache hit.
     */
    std::vector<PathCommand> commands_;

    /**
     * @brief Raster bounds used when generating the cached runs.
     */
    RasterBounds clip_{};

    /**
     * @brief Interior rule used by scan conversion.
     */
    FillRule rule_ = FillRule::WINDING;

    /**
     * @brief Coverage mode used by scan conversion.
     */
    Antialias antialias_ = Antialias::GRAY;

    /**
     * @brief Maximum curve approximation deviation in device pixels.
     */
    double tolerance_ = 0.0;

    /**
     * @brief Disjoint rectangle runs with their quantized coverage values.
     */
    std::vector<CoverageRun> runs_;

    /**
     * @brief Count of leading single-pixel samples grouped for unordered batch replay.
     */
    std::size_t edge_count_ = 0;

    /**
     * @brief Whether this key was populated by a completed scan conversion.
     */
    bool valid_ = false;

    /**
     * @brief True after a second matching draw has populated the runs.
     */
    bool recorded_ = false;

    /**
     * @brief Whether the path exceeded the maximum retained run count.
     */
    bool overflow_ = false;
};

}
#endif
