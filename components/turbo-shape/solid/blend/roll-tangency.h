/**
 * @file roll-tangency.h
 * @brief Resolves terminal contact between two perpendicular fillets.
 */

#ifndef TS_SOLID_BLEND_ROLL_TANGENCY_H
#define TS_SOLID_BLEND_ROLL_TANGENCY_H

#include "roll-station.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Locates the mutual tangency on the common plane of two quarter cylinders.
 * @param large First support in decreasing radius order.
 * @param small Second support on the perpendicular edge.
 * @return Endpoint with both chart velocities, or no value for invalid contact.
 */
[[nodiscard]] std::optional<RollStation> RollContact(
    const FilletRoll& large,
    const FilletRoll& small) noexcept;

/**
 * @brief Intersects the two parabolic Dupin sections in the first principal frame.
 * @param large First cylindrical support.
 * @param small Second cylindrical support.
 * @param a Corrected UV on the large roll.
 * @param b Corrected UV on the small roll.
 * @param incoming Direction used to choose the continuous branch.
 * @return Oriented tangent or no value if either curvature frame is singular.
 */
[[nodiscard]] std::optional<glm::dvec3> ContactTangent(
    const FilletRoll& large,
    const FilletRoll& small,
    glm::dvec2        a,
    glm::dvec2        b,
    glm::dvec3        incoming) noexcept;

}

#endif
