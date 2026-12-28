/**
 * @file volume-phase.h
 * @brief Shared angular density for real-time and path-integrated homogeneous scattering.
 */

#ifndef NXR_RENDER_SVM_NODES_VOLUME_PHASE_H
#define NXR_RENDER_SVM_NODES_VOLUME_PHASE_H

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <cmath>
#include <numbers>

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate the normalized Henyey-Greenstein distribution.
 * @param incoming Unit propagation direction from the previous vertex.
 * @param outgoing Unit direction to the sampled light or next vertex.
 * @param g Mean scattering cosine, strictly between -1 and 1.
 * @return Probability density per steradian.
 */
[[nodiscard]] inline float VolumePhase(glm::vec3 incoming, glm::vec3 outgoing, float g) noexcept {
    /*
     * The squared chord retains angular separation near either pole when a
     * dot product would round to exactly one and lose the narrow peak.
     */
    const float h           = std::abs(g);
    const float width       = 1.f - h;
    const auto  chord       = g < 0 ? incoming + outgoing : incoming - outgoing;
    const float denominator = width * width + h * glm::dot(chord, chord);
    return width * (1.f + h) /
           (4.f * std::numbers::pi_v<float> * denominator * std::sqrt(denominator));
}

}

#endif
