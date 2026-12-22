/**
 * @file knot-check.h
 * @brief Reports simultaneous knot removal and an upper bound on deviation.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_KNOT_CHECK_H
#define TS_SOLID_NET_KNOT_CHECK_H

#include "control-net.h"

#include <utility>

namespace XOS::TS::Solid {

/**
 * @brief Outcome of the polynomial removal test.
 */
enum class KnotStatus {
    /**
     * @brief The counts were unchanged.
     */
    NONE_REMOVABLE,
    /**
     * @brief A reduced surface passed the bound.
     */
    REMOVABLE,
    /**
     * @brief The polynomial bound does not apply.
     */
    RATIONAL,
    /**
     * @brief Both bases must be clamped.
     */
    UNCLAMPED,
    /**
     * @brief Tolerance must be finite and positive.
     */
    TOLERANCE,
    /**
     * @brief The candidate could not be certified within tolerance.
     */
    PAST_TOLERANCE,
    /**
     * @brief The removal or comparison failed.
     */
    FAILED
};

/**
 * @brief Knot multiplicities that can be removed together.
 */
struct KnotCheck {
    /**
     * @brief Outcome including the reason for skipping.
     */
    KnotStatus status_ = KnotStatus::FAILED;

    /**
     * @brief Knot value and number of removed copies by direction.
     */
    std::array<std::vector<std::pair<double, std::size_t>>, 2> removed_;

    /**
     * @brief Certified reduced control counts.
     */
    NetIndex count_{};

    /**
     * @brief Certified maximum displacement in model units.
     */
    double bound_ = 0.;
};

}

#endif
