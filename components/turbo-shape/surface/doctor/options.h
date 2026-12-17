/**
 * @file options.h
 * @brief Local model tolerances and limits on changes made during solid repair.
 */

#ifndef TS_SURFACE_DOCTOR_OPTIONS_H
#define TS_SURFACE_DOCTOR_OPTIONS_H

#include <cstddef>

namespace XOS::TS::Surface::Doctor {

/**
 * @brief Combines scale-dependent tests with caller-specified model units.
 */
struct Options {
    /**
     * @brief Minimum usable length as a fraction of the live bounding-box diagonal.
     */
    double relative_tolerance_ = 1e-7;

    /**
     * @brief Absolute lower bound on edge length and face altitude in model units.
     */
    double minimum_length_ = 0;

    /**
     * @brief Absolute area threshold in square model units, in addition to the altitude test.
     */
    double minimum_area_ = 0;

    /**
     * @brief Maximum distance between opposing seam endpoints. Zero uses four length tolerances.
     */
    double stitch_distance_ = 0;

    /**
     * @brief Optional maximum edge count of a hole to cap. Zero leaves the count unrestricted.
     */
    size_t max_hole_edges_ = 0;
};

}

#endif
