/**
 * @file
 * @brief Models simple Cartesian firmware lookahead and feasible junction speeds.
 */

#include "motion-time.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Limits entry speed by the turn angle and forward acceleration distance.
 * @param displacement XYZ or isolated E displacement.
 * @param speed Commanded feed in mm/s.
 * @param travel Whether this move uses the travel acceleration.
 */
void MotionTime::Add(glm::dvec4 displacement, double speed, bool travel) {
    const double length = glm::length(displacement);
    if (length == 0.0) {
        return;
    }
    const auto   direction    = displacement / length;
    const double acceleration = displacement.w != 0.0 ? profile_.retract_acceleration_
                                : travel              ? profile_.travel_acceleration_
                                                      : profile_.print_acceleration_;
    double       entry        = 0.0;
    if (!moves_.empty()) {
        const auto&  last   = moves_.back();
        const double cosine = std::clamp(glm::dot(direction, last.direction_), -1.0, 1.0);
        // Retraction stops the spatial axes; never blend extrusion-only and Cartesian motion.
        if ((direction.w == 0.0) == (last.direction_.w == 0.0)) {
            entry = std::min(
                {speed * speed,
                 last.speed_ * last.speed_,
                 last.entry_squared_ + 2.0 * last.acceleration_ * last.length_});
            if (cosine < 1.0 - 1e-12) {
                const double sineHalf = std::sqrt((1.0 + cosine) * 0.5);
                entry                 = std::min(
                    entry,
                    std::min(acceleration, last.acceleration_) * profile_.junction_deviation_ *
                        sineHalf / (1.0 - sineHalf));
            }
        }
    }
    moves_.push_back({direction, length, speed, acceleration, entry});
}

/**
 * @brief Propagates final braking backwards, then integrates the achievable speed of each move.
 * @return Estimated motion seconds.
 */
double MotionTime::Seconds() noexcept {
    double exit = 0.0, total = 0.0;
    for (auto it = moves_.rbegin(); it != moves_.rend(); ++it) {
        const double a = it->acceleration_, length = it->length_;
        const double entry  = std::min(it->entry_squared_, exit + 2.0 * a * length);
        const double peak2  = std::min(it->speed_ * it->speed_, 0.5 * (entry + exit) + a * length);
        const double peak   = std::sqrt(peak2);
        const double cruise = std::max(0.0, length - (2.0 * peak2 - entry - exit) / (2.0 * a));
        total += (2.0 * peak - std::sqrt(entry) - std::sqrt(exit)) / a + cruise / peak;
        exit = entry;
    }
    return total;
}

}
