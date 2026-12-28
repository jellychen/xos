/**
 * @file run-on-column.h
 * @brief Describes the run-on volume beyond a drilling plane.
 * @details C++20 adaptation of SolidCraft kernel-api RunOnColumn. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_RUN_ON_COLUMN_H
#define TS_SOLID_HELD_RUN_ON_COLUMN_H

#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Finite drilling column clipped above its start plane and inside a caller-provided box.
 */
struct RunOnColumn {
    /**
     * @brief Start of the axis and direction to normalize.
     */
    glm::dvec3 origin_{}, normal_{0., 0., 1.};

    /**
     * @brief Positive cylinder radius and axial travel in model units.
     */
    double radius_ = 0., top_ = 0.;

    /**
     * @brief Inclusive world-space query box.
     */
    glm::dvec3 column_min_{}, column_max_{};

    /**
     * @brief Excluded initial axial distance and positive clearance margin.
     */
    double plane_limit_ = 0., margin_ = 0.;
};

}

#endif
