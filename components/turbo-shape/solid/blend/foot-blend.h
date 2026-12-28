/**
 * @file foot-blend.h
 * @brief Constructs a separate solid between the two legs at an inside corner.
 * @details C++20 adaptation of SolidCore FootBlend. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_FOOT_BLEND_H
#define TS_SOLID_BLEND_FOOT_BLEND_H

#include "solid/topo/body.h"

#include <array>

namespace XOS::TS::Solid {

/**
 * @brief Builds a square-ended bead on a straight concave edge between planar faces.
 * @param body Borrowed source. The bead is a new solid and leaves the source unchanged.
 * @param edge Model-space pick near the joint.
 * @param legs Ordered toe distances. Directed line sweeps retain the stitched wall first.
 * Other edges use their stored pair order.
 * @param sagitta Signed height above the chord, positive away from the joint.
 * @return Closed bead, or a failed handle on unsupported, unsafe or cancelled requests.
 */
[[nodiscard]] Body
FootBlendBody(const Body& body, glm::dvec3 edge, std::array<double, 2> legs, double sagitta = 0.);

}

#endif
