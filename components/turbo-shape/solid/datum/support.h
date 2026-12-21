/**
 * @file support.h
 * @brief Constructs reference geometry on untrimmed analytic surfaces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_DATUM_SUPPORT_H
#define TS_SOLID_DATUM_SUPPORT_H

#include "line.h"

#include "solid/surface/surface.h"

namespace XOS::TS::Solid {

/**
 * @brief Finds the oriented axis of a cylinder, cone or torus.
 * @param surface Analytic support or tagged linear-radius chart.
 * @return Axis pointing away from the apex for a cone, otherwise the native axis.
 */
[[nodiscard]] std::optional<DatumLine> SurfaceAxis(const Surface& surface) noexcept;

/**
 * @brief Queries the unique centre of a sphere or ring torus.
 * @param surface Analytic support or tagged linear-radius chart.
 * @return Centre when defined.
 */
[[nodiscard]] std::optional<glm::dvec3> SurfaceCentre(const Surface& surface) noexcept;

/**
 * @brief Projects onto the full analytic support, independently of face trims.
 * @param surface Analytic support or tagged linear-radius chart.
 * @param point World query point.
 * @return Foot with its outward normal, or no value for ambiguous feet.
 */
[[nodiscard]] std::optional<DatumLine> SurfaceFootAndNormal(
    const Surface& surface,
    glm::dvec3     point) noexcept;

/**
 * @brief Finds the position facing a reference direction on the side of the pick.
 * @param surface Analytic support or tagged linear-radius chart.
 * @param at Pick determining side and level.
 * @param towards Reference direction.
 * @param angle Signed angular offset in radians.
 * @return Point on the selected generator, outer torus equator or sphere. A plane retains the pick.
 */
[[nodiscard]] std::optional<glm::dvec3>
FacingPoint(const Surface& surface, glm::dvec3 at, glm::dvec3 towards, double angle) noexcept;

}

#endif
