/**
 * @file volume-integral.h
 * @brief Integrate homogeneous transport over a constant source segment.
 */

#ifndef NXR_RENDER_SVM_NODES_VOLUME_INTEGRAL_H
#define NXR_RENDER_SVM_NODES_VOLUME_INTEGRAL_H

#include <glm/vec3.hpp>

#include <limits>

namespace XOS::Nerion::Detail {

/**
 * @brief Compute the effective path length after Beer-Lambert attenuation.
 * @param extinction Per-channel nonnegative attenuation per world unit.
 * @param length Segment length in world units, possibly an unbounded ray.
 * @param survival Full-segment transmittance shared with free-flight sampling.
 * @return Integrated attenuation in world units. Discard divergent channels on an open ray.
 */
[[nodiscard]] inline glm::vec3
VolumeIntegral(glm::vec3 extinction, float length, glm::vec3 survival) noexcept {
    glm::vec3 integral{};
    for (int channel = 0; channel < 3; ++channel) {
        const float rate = extinction[channel];
        if (rate == 0.f) {
            integral[channel] = length < std::numeric_limits<float>::max() ? length : 0.f;
            continue;
        }
        /*
         * Avoid losing a weak optical depth when survival rounds to one.
         * The smooth limit at zero is L, including an emitting vacuum.
         */
        const float depth = rate * length;
        integral[channel] = depth < 1.e-3f ? length * (1.f - depth * (0.5f - depth / 6.f))
                                           : (1.f - survival[channel]) / rate;
    }
    return integral;
}

}

#endif
