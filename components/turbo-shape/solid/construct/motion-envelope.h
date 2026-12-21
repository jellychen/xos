/**
 * @file motion-envelope.h
 * @brief Builds certified envelopes of polygonal and rotational tools.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_MOTION_ENVELOPE_H
#define TS_SOLID_CONSTRUCT_MOTION_ENVELOPE_H

#include "solid/topo/rotation-axis.h"
#include "solid/topo/round-profile.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Translates a planar shell using its moving and stationary faces.
 * @param body Polyhedral tool.
 * @param by World displacement.
 * @return The envelope or an empty result.
 */
[[nodiscard]] Body SlidePlanes(const Body& body, glm::dvec3 by);

/**
 * @brief Turns a straight prism about a normal to its sketch.
 * @param body Tool with a planar section.
 * @param axis Unit axis.
 * @param angle Right-handed angle in radians.
 * @return The envelope or an empty result.
 */
[[nodiscard]] Body TurnPrism(const Body& body, const RotationAxis& axis, double angle);

/**
 * @brief Moves a complete round profile along a line.
 * @param profile Verified round tool.
 * @param by World displacement.
 * @return The envelope or an empty result.
 */
[[nodiscard]] Body SlideRound(const RoundProfile& profile, glm::dvec3 by);

/**
 * @brief Turns a circular tool about a parallel axis.
 * @param profile Verified round tool.
 * @param axis Unit axis.
 * @param angle Right-handed angle in radians.
 * @return The envelope or an empty result.
 */
[[nodiscard]] Body TurnRound(const RoundProfile& profile, const RotationAxis& axis, double angle);

}

#endif
