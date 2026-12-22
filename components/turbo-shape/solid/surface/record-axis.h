/**
 * @file record-axis.h
 * @brief Retains the analytic frame and parameters of a round surface.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_RECORD_AXIS_H
#define TS_SOLID_SURFACE_RECORD_AXIS_H

#include "plane.h"

namespace XOS::TS::Solid {

/**
 * @brief Analytic record type before trimming.
 */
enum class RecordKind {
    /**
     * @brief Circular cylinder with unbounded axial coordinate.
     */
    CYLINDER,
    /**
     * @brief Cone with an affine radius along the axis.
     */
    CONE,
    /**
     * @brief Sphere in longitude and latitude.
     */
    SPHERE,
    /**
     * @brief Torus with an independent tube angle origin.
     */
    TORUS
};

/**
 * @brief Untrimmed surface of revolution as read from a geometry record.
 */
struct RecordAxis {
    /**
     * @brief Discriminator for the radius and angle fields.
     */
    RecordKind kind_ = RecordKind::CYLINDER;
    /**
     * @brief Origin and two radial axes with their original directions.
     */
    PlaneForm frame_{};
    /**
     * @brief Radius at height zero or major radius of a torus.
     */
    double radius_ = 1.;
    /**
     * @brief Change in cone radius per unit height, equal to the tangent of the half angle.
     */
    double slope_ = 0.;
    /**
     * @brief Minor radius of a torus and tube angle in radians at V equal to zero.
     */
    double minor_ = 0., tube_ = 0.;
};

}

#endif
