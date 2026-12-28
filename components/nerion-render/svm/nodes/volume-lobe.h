/**
 * @file volume-lobe.h
 * @brief A homogeneous contribution to the angular scattering distribution.
 */
#ifndef NXR_RENDER_SVM_NODES_VOLUME_LOBE_H
#define NXR_RENDER_SVM_NODES_VOLUME_LOBE_H

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Store the phase and its spectral coefficient after all closure weights.
 */
struct VolumeLobe {
    /**
     * @brief Per-channel scattering per world unit.
     */
    glm::vec3 scattering_{};

    /**
     * @brief Device-independent phase parameters. Nonnegative Y denotes (g, alpha).
     * @details Y of -1 denotes the precomputed Fournier-Forand scale, exponent
     * and quadrupole coefficient in X, Z and W.
     */
    glm::vec4 phase_{};

    /**
     * @brief Normalized mean RGB weight used for both sampling and angular MIS.
     */
    float probability_{1.f};
};

}

#endif
