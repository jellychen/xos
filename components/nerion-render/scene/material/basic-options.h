/**
 * @file basic-options.h
 * @brief Coverage and face policy for unlit meshes.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_BASIC_OPTIONS_H
#define NXR_RENDER_SCENE_MATERIAL_BASIC_OPTIONS_H

#include "../texture.h"
#include "environment-parameters.h"

// Keep the legacy enumerator valid under any include order without changing Win32's macro.
#pragma push_macro("OPAQUE")
#undef OPAQUE

namespace XOS::Nerion {

/**
 * @brief Choose how a basic material uses its base color alpha and renders back faces.
 */
struct MeshBasicOptions {
    /**
     * @brief Select the role of base color alpha in the color and shadow passes.
     */
    enum class AlphaMode {
        /**
         * @brief Multiply color and texture alpha into coverage for native and blended materials.
         */
        TEXTURE_ALPHA,
        /**
         * @brief Ignore the base color and texture alpha.
         */
        OPAQUE_ALPHA,
        /**
         * @brief Compatibility alias. Use OPAQUE_ALPHA in source that uses Win32 headers.
         */
        OPAQUE = OPAQUE_ALPHA,
        /**
         * @brief Discard samples below the cutoff, then use uniform opacity on surviving samples.
         */
        MASK,
    };

    /**
     * @brief Coverage policy. Native materials default to using their texture alpha.
     */
    AlphaMode alpha_mode_{AlphaMode::TEXTURE_ALPHA};

    /**
     * @brief Base color factor times texture alpha required by MASK mode.
     */
    float alpha_cutoff_{0.5f};

    /**
     * @brief Render both faces by default. glTF imports use the asset's doubleSided value.
     */
    bool double_sided_{true};

    /**
     * @brief Multiply coverage by the green channel of this optional data texture.
     * @details Use TEXTURE_ALPHA with transparency enabled, or MASK for camera and shadow cutouts.
     */
    std::shared_ptr<const Texture> alpha_map_;

    /**
     * @brief Replace the default white irradiance with this optional baked light texture.
     * @details Use a linear color texture. Select a second UV set through its sampling options.
     */
    std::shared_ptr<const Texture> light_map_;

    /**
     * @brief Scale baked irradiance. A bound light map with zero intensity produces black.
     */
    float light_map_intensity_{1.0f};

    /**
     * @brief Modulate baked irradiance by the red channel of this optional data texture.
     * @details Use a linear data texture with its own UV channel and transform.
     */
    std::shared_ptr<const Texture> ao_map_;

    /**
     * @brief Interpolate between full irradiance at zero and the authored AO at one.
     */
    float ao_map_intensity_{1.0f};

    /**
     * @brief Optional cube reflection or refraction applied after baked irradiance.
     * @details Set environment_.env_map_ to a CubeTexture or CubeRenderTarget::GetTexture().
     *          Configure the blend, orientation and strength on the same settings object.
     */
    MeshEnvironmentParameters environment_{};

    /**
     * @brief Multiply the environment blend by the red channel of this optional texture.
     * @details Choose a linear data texture. Its UV selector and transform are independent.
     */
    std::shared_ptr<const Texture> specular_map_;
};

}  // namespace XOS::Nerion

#pragma pop_macro("OPAQUE")
#endif
