/**
 * @file principled-volume-inputs.h
 * @brief Named parameters for a scattering, absorbing and thermally emitting medium.
 */

#ifndef NXR_RENDER_SHADER_PRINCIPLED_VOLUME_INPUTS_H
#define NXR_RENDER_SHADER_PRINCIPLED_VOLUME_INPUTS_H

#include "shader-input.h"

#include <string>

namespace XOS::Nerion {

/**
 * @brief Bind uniform values or reusable graph outputs to a Principled Volume.
 * @details Use an empty temperature attribute for an authored temperature on
 * a closed mesh without a temperature grid in both rendering modes.
 */
struct PrincipledVolumeInputs {
    /**
     * @brief Linear RGB fraction of scattered light.
     */
    ShaderInput color_{0.5f};

    /**
     * @brief Extinction scale per world unit before applying color.
     */
    ShaderInput density_{1.f};

    /**
     * @brief Henyey-Greenstein mean cosine, positive for forward scattering.
     */
    ShaderInput anisotropy_{0.f};

    /**
     * @brief Transmission tint controlling the unscattered fraction.
     */
    ShaderInput absorption_color_{0.f};

    /**
     * @brief Multiplier for the direct source independent of density.
     */
    ShaderInput emission_strength_{0.f};

    /**
     * @brief Linear RGB source before scaling by emission strength.
     */
    ShaderInput emission_color_{1.f};

    /**
     * @brief Strength of the additional thermal source. Zero disables it.
     */
    ShaderInput blackbody_intensity_{0.f};

    /**
     * @brief Linear RGB multiplier for thermal radiance.
     */
    ShaderInput blackbody_tint_{1.f};

    /**
     * @brief Temperature in kelvin before attribute modulation.
     */
    ShaderInput temperature_{1000.f};

    /**
     * @brief Optional volume field multiplying the scattering color.
     */
    std::string color_attribute_{};

    /**
     * @brief Volume density field name. Missing fields leave the scalar unchanged.
     */
    std::string density_attribute_{"density"};

    /**
     * @brief Volume temperature field name. Empty disables attribute lookup.
     */
    std::string temperature_attribute_{"temperature"};
};

}

#endif
