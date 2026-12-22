/**
 * @file rotation-axis.h
 * @brief Queries whole solids of revolution and generates circular station samples.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_ROTATION_AXIS_H
#define TS_SOLID_TOPO_ROTATION_AXIS_H

#include "body.h"

namespace XOS::TS::Solid {

/**
 * @brief A point on a line and its directed axis in model coordinates.
 */
struct RotationAxis {
    /**
     * @brief Level zero and the positive height direction.
     */
    glm::dvec3 origin_{}, direction_{0., 0., 1.};
};

/**
 * @brief Finds the shared line of a closed solid with coaxial analytic faces and square caps.
 * @param body Immutable solid to inspect.
 * @return Unit axis based at the first verified cylinder origin, cone apex or torus centre.
 * Returns no value for an unsupported, partial or indeterminate revolution.
 */
[[nodiscard]] std::optional<RotationAxis> RevolutionAxis(const Body& body);

/**
 * @brief Samples one positive turn without duplicating the first point.
 * @param axis Reference line with a nonzero direction.
 * @param level Signed distance from its origin along the unit direction.
 * @param radius Signed distance in the normal plane.
 * @param count Number of evenly spaced points.
 * @return Ordered points, possibly empty, or no value for an invalid frame or numeric overflow.
 */
[[nodiscard]] std::optional<std::vector<glm::dvec3>>
PointsRoundAxis(const RotationAxis& axis, double level, double radius, std::size_t count);

}

#endif
