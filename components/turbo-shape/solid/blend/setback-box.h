/**
 * @file setback-box.h
 * @brief Collects face and edge geometry for a three-way setback on a rectangular stock.
 * @details Adapted from SMLib SmFilletCorner and SmFilletGeom. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_SETBACK_BOX_H
#define TS_SOLID_BLEND_SETBACK_BOX_H

#include "solid/topo/body.h"

#include <array>
#include <optional>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Evaluates the six intermediate supports without assembling a solid.
 * @details The patches carry no topology or manifold certification.
 * @param vertex Selected vertex.
 * @param diagonal Directed diagonal.
 * @param radius Contact radius of all three fillets.
 * @param distance Travel specified at that vertex.
 * @param curvature Select quintic sections instead of rational quarter circles.
 * @return Six ordered sectors or no value if the fit fails.
 */
[[nodiscard]] std::optional<std::array<Surface, 6>> CornerSurfaces(
    glm::dvec3 vertex,
    glm::dvec3 diagonal,
    double     radius,
    double     distance,
    bool       curvature);

/**
 * @brief Rebuilds the six stock planes, three stopped rolls and one six-patch corner.
 * @param vertex Original common vertex of the picks.
 * @param diagonal Vector from the selected corner to its opposite.
 * @param radius Rolling radius.
 * @param distance Setback measured along the original incident edges.
 * @return A complete shell or an invalid handle when geometry or topology fails.
 */
[[nodiscard]] Body
SetbackBox(glm::dvec3 vertex, glm::dvec3 diagonal, double radius, double distance);

/**
 * @brief Rebuilds the stopped rolls with a selectable cross-section generator.
 * @param vertex Original common vertex of the picks.
 * @param diagonal Vector from the selected corner to its opposite.
 * @param radius Rolling radius.
 * @param distance Setback measured along the original incident edges.
 * @param curvature Select quintic sections instead of rational quarter circles.
 * @return A complete shell or an invalid handle when geometry or topology fails.
 */
[[nodiscard]] Body
SetbackBox(glm::dvec3 vertex, glm::dvec3 diagonal, double radius, double distance, bool curvature);

}

#endif
