/**
 * @file volume-coefficients.h
 * @brief Homogeneous volume operand shared by the material and closure compilers.
 */

#ifndef NXR_NERION_RENDER_SVM_NODES_VOLUME_COEFFICIENTS_H
#define NXR_NERION_RENDER_SVM_NODES_VOLUME_COEFFICIENTS_H

#include <glm/vec3.hpp>

#include <memory>

namespace XOS::Nerion::Detail {
struct Inputs;
struct VolumeDistribution;

/**
 * @brief Store extinction before integration so mixtures combine in coefficient space.
 */
struct VolumeCoefficients {
    /**
     * @brief Linear RGB absorption coefficients per world unit.
     */
    glm::vec3 absorption_{};

    /**
     * @brief Linear RGB scattering coefficients per world unit.
     */
    glm::vec3 scattering_{};

    /**
     * @brief Signed radiance per unit length before integration along the view ray.
     */
    glm::vec3 emission_{};

    /**
     * @brief Preserve the coefficient transport path across edits through zero density.
     */
    bool explicit_coefficients_{};

    /**
     * @brief Henyey-Greenstein parameter or aggregate for overlapping media.
     */
    float anisotropy_{};

    /**
     * @brief Record the presence of a scattering node even at zero weight.
     */
    bool has_scatter_{};

    /**
     * @brief Weighted phase accumulated separately for the real-time closure.
     */
    float forward_anisotropy_{};

    /**
     * @brief Shared phase list. Empty for the inline single Henyey-Greenstein case.
     */
    std::shared_ptr<const VolumeDistribution> distribution_{};

    /**
     * @brief Read independent absorption, scattering and source coefficients.
     * @param inputs Frozen node with resolved uniform inputs.
     * @return Validated transport coefficients in inverse world units.
     * @throws std::domain_error For negative extinction terms or unsupported inputs.
     */
    [[nodiscard]] static VolumeCoefficients FromInputs(const Inputs& inputs);

    /**
     * @brief Resolve a homogeneous Principled Volume on a mesh without voxel attributes.
     * @param inputs Authored color, extinction and thermal sockets.
     * @param forward Use real-time field defaults, thresholds and spectrum filtering.
     * @return Optical and source coefficients before weighting by a shader combiner.
     * @throws std::domain_error For unsupported sockets or nonfinite optical quantities.
     */
    [[nodiscard]] static VolumeCoefficients Principled(const Inputs& inputs, bool forward);

    /**
     * @brief Lower the active angular inputs of one scattering node.
     * @param inputs Frozen scalar sockets and the selected phase.
     * @param scattering Linear scattering per world unit.
     * @return Phase distribution with a separate real-time angular parameter.
     * @throws std::domain_error For unsupported parameters or a nonfinite coefficient.
     */
    [[nodiscard]] static VolumeCoefficients Scatter(const Inputs& inputs, glm::vec3 scattering);

    /**
     * @brief Combine the participating terms of Add Shader or Mix Shader.
     * @param first First homogeneous branch.
     * @param second Second homogeneous branch.
     * @param a Weight of the first closure.
     * @param b Weight of the second closure.
     * @return A mixture with repeated lobes coalesced and all RGB weights retained.
     * @throws std::domain_error For nonfinite extinction.
     */
    [[nodiscard]] static VolumeCoefficients
    Combine(const VolumeCoefficients& first, const VolumeCoefficients& second, float a, float b);
};

}

#endif
