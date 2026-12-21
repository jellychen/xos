/**
 * @file path-station.h
 * @brief Shares arc length stations between path evaluation and section placement.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_PATH_STATION_H
#define TS_SOLID_CONSTRUCT_PATH_STATION_H

#include "point-sweep.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief A path sample or the common plane of a corner.
 */
struct PathStation {
    /**
     * @brief Path position and forward unit tangent, using the angle bisector at corners.
     */
    glm::dvec3 point_{}, tangent_{};

    /**
     * @brief Distance from the start, unit stretch direction and excess mitre factor.
     */
    double     length_ = 0.;
    glm::dvec3 across_{};
    double     excess_ = 0.;

    /**
     * @brief Actual outgoing tangent at a mitre, zero elsewhere.
     */
    glm::dvec3 outgoing_{};
};

/**
 * @brief Computes absolute section placements, with no published partial result.
 * @param path Unit tangents and accumulated arc lengths.
 * @param normal Oriented profile normal.
 * @param options Section transport, deformation and rail constraints.
 * @return Section maps or an empty vector for an invalid motion.
 */
[[nodiscard]] std::vector<glm::dmat4>
PlaceSections(std::span<const PathStation> path, glm::dvec3 normal, const SweepOptions& options);
}

#endif
