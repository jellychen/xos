/**
 * @file wall-scan.h
 * @brief Reports wall thickness, point classifications and scan intervals.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_WALL_SCAN_H
#define TS_SOLID_QUERY_WALL_SCAN_H

#include "wall-run.h"

#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Sampling result in the input order and model units.
 */
struct WallScan {
    /**
     * @brief Nearest eligible back plane at the origin, or zero if none was found.
     */
    double thickness_ = 0.;

    /**
     * @brief Whether a sampled ray traversed a hollow and whether the nearest back slopes.
     */
    bool tube_ = false, taper_ = false;

    /**
     * @brief Point classifications and final exit depths, zero for non-flat readings.
     */
    std::vector<WallVerdict> points_;
    std::vector<double>      exits_;

    /**
     * @brief Ordered runs beginning at parameter zero for every segment.
     */
    std::vector<std::vector<WallRun>> lines_;
};

}

#endif
