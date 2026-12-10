/**
 * @file
 * @brief Accumulates Cartesian and extruder-only moves for two-pass velocity planning.
 */

#ifndef PRINTER_SLICER_FORMATS_MOTION_TIME_H
#define PRINTER_SLICER_FORMATS_MOTION_TIME_H

#include "../motion-profile.h"

#include <vector>
#include <glm/vec4.hpp>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief One commanded move with velocity limits and its unit XYZE direction.
 */
struct TimedMove {
    /**
     * @brief Unit spatial or filament-only direction for the junction calculation.
     */
    glm::dvec4 direction_;
    /**
     * @brief Length (mm), feed (mm/s), acceleration (mm/s²), and squared entry velocity.
     */
    double length_, speed_, acceleration_, entry_squared_;
};

/**
 * @brief Time estimator sharing the exporter's actual sequence and feature feed rates.
 */
class MotionTime {
public:

    /**
     * @brief Stores the motion limits for the duration of one estimate.
     * @param profile Valid positive acceleration limits.
     */
    explicit MotionTime(const MotionProfile& profile) : profile_(profile) {
    }

    /**
     * @brief Records one nonzero spatial or filament-only move.
     * @param displacement XYZ displacement or isolated E displacement, in millimeters.
     * @param speed Commanded speed in millimeters per second.
     * @param travel Whether this is non-extruding spatial motion.
     */
    void Add(glm::dvec4 displacement, double speed, bool travel);
    /**
     * @brief Propagates braking distances and integrates each triangular or trapezoidal profile.
     * @return Seconds from the first move through the final stop.
     */
    double Seconds() noexcept;

private:

    /**
     * @brief Machine limits and ordered moves for braking lookahead.
     */
    MotionProfile          profile_;
    std::vector<TimedMove> moves_;
};

}

#endif
