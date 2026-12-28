/**
 * @file curvature-section.h
 * @brief Builds exact cross sections between the rails of straight edge fillets.
 * @details C++20 adaptation of NVIDIA SMLib and SolidCore blend geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_CURVATURE_SECTION_H
#define TS_SOLID_BLEND_CURVATURE_SECTION_H

#include "blend.h"

#include <array>
#include <optional>

namespace XOS::TS::Solid {

namespace Detail {

/**
 * @brief Replaces planar chords by tangent conics or curvature-continuous sections.
 * @param body Original planar solid.
 * @param edits Independent edges with ROUND or DISTANCES contact laws.
 * @return Checked shell, or a failed handle if a section or a trim is unsupported.
 */
[[nodiscard]] Body CurvatureBlend(const Body& body, std::span<const EdgeBlend> edits);

/**
 * @brief Solves the NVIDIA fair derivative length and interpolates a planar quintic.
 * @param first First rolling contact.
 * @param second Second rolling contact.
 * @param corner Intersection of the two endpoint tangents.
 * @return Homogeneous controls or no value on a degenerate section.
 */
[[nodiscard]] std::optional<std::array<glm::dvec4, 6>>
FairQuintic(glm::dvec3 first, glm::dvec3 second, glm::dvec3 corner);

/**
 * @brief Constructs the rational conic tangent at independent contact points.
 * @param first First contact point.
 * @param second Second contact point.
 * @param n0 Unit normal at the first contact.
 * @param n1 Unit normal at the second contact.
 * @return Homogeneous controls or no value on a degenerate wedge.
 */
[[nodiscard]] std::optional<std::array<glm::dvec4, 3>>
TangentConic(glm::dvec3 first, glm::dvec3 second, glm::dvec3 n0, glm::dvec3 n1);

}

}

#endif
