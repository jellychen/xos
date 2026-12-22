/**
 * @file gap-outlier.h
 * @brief Identifies one break in a crease trend.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_GAP_OUTLIER_H
#define TS_SOLID_NET_GAP_OUTLIER_H

#include "control-net.h"

namespace XOS::TS::Solid {

/**
 * @brief Local gap deviation resolved along and across the reference line.
 */
struct GapOutlier {
    /**
     * @brief Index along the crease.
     */
    std::size_t index_ = 0;

    /**
     * @brief Point on the more bent line at this index.
     */
    NetIndex point_{};

    /**
     * @brief Measured, expected and absolute difference.
     */
    double gap_ = 0., law_gap_ = 0., off_ = 0.;

    /**
     * @brief Magnitudes parallel and normal to the local tangent.
     */
    double along_ = 0., across_ = 0.;

    /**
     * @brief True when the parallel component dominates.
     */
    bool along_run_ = false;
};

}

#endif
