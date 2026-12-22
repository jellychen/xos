/**
 * @file pull-face.h
 * @brief Describes one planar face relative to a parting plane and pull.
 * @details C++20 adaptation of SolidCore pull_side. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_PULL_FACE_H
#define TS_SOLID_QUERY_PULL_FACE_H

#include <cstddef>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Planar pull facts in the immutable snapshot's face order.
 */
struct PullFace {
    /**
     * @brief Direction of the face relative to the pull axis.
     */
    enum class Lie {
        /**
         * @brief The face extends along the pull.
         */
        ALONG,

        /**
         * @brief The face is perpendicular to the pull.
         */
        ACROSS,

        /**
         * @brief The face is inclined.
         */
        OTHER
    };

    /**
     * @brief Face orientation and first matching coplanar face in this snapshot.
     */
    Lie         lie_   = Lie::OTHER;
    std::size_t plane_ = 0;

    /**
     * @brief Lower and upper angles between outward normal and pull in radians.
     */
    glm::dvec2 normal_angles_{};

    /**
     * @brief Whether the backward ray meets a floor above the parting plane.
     */
    bool overhang_ = false;
};

}

#endif
