/**
 * @file crease-run.h
 * @brief Describes irregular variations along a close pair of control lines.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_CREASE_RUN_H
#define TS_SOLID_NET_CREASE_RUN_H

#include "gap-outlier.h"
#include "run-gap.h"

namespace XOS::TS::Solid {

/**
 * @brief Direction of the retained gap samples.
 */
enum class GapTrend {
    /**
     * @brief Variation remains below the floor.
     */
    STEADY,
    /**
     * @brief Gaps increase.
     */
    RISING,
    /**
     * @brief Gaps decrease.
     */
    FALLING,
    /**
     * @brief The trend reverses at least once.
     */
    TURNING
};

/**
 * @brief Contiguous run whose gaps turn or contain isolated deviations.
 */
struct CreaseRun {
    /**
     * @brief Zero for adjacent U indices, one for adjacent V indices.
     */
    unsigned direction_ = 0;

    /**
     * @brief Adjacent line indices and inclusive interval along them.
     */
    NetIndex lines_{}, run_{};

    /**
     * @brief All samples before outlier removal.
     */
    std::vector<RunGap> gaps_;

    /**
     * @brief Trend after outlier removal.
     */
    GapTrend trend_ = GapTrend::STEADY;

    /**
     * @brief First and last retained gaps.
     */
    double start_ = 0., end_ = 0.;

    /**
     * @brief Longest nearly coincident prefix or suffix of retained samples.
     */
    std::optional<NetIndex> hard_;

    /**
     * @brief Slips in increasing control index order.
     */
    std::vector<GapOutlier> outliers_;

    /**
     * @brief Significant reversals in the retained gaps.
     */
    std::size_t turns_ = 0;

    /**
     * @brief Midpoint of the adjacent Greville parameters.
     */
    double parameter_ = 0.;

    /**
     * @brief Suggested crease knot multiplicity.
     */
    unsigned multiplicity_ = 0;

    /**
     * @brief Midpoint between the lines at the middle sample.
     */
    glm::dvec3 midpoint_{};
};

}

#endif
