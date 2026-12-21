/**
 * @file light-shadow.h
 * @brief Parameters shared by directional, point and spot shadow cameras.
 */

#ifndef NXR_RENDER_SCENE_LIGHT_LIGHT_SHADOW_H
#define NXR_RENDER_SCENE_LIGHT_LIGHT_SHADOW_H

namespace XOS::Nerion {

/**
 * @brief Configure a light's shadow camera and depth comparison through its shadow member.
 */
struct LightShadow {
    /**
     * @brief Nearest shadow caster distance from the light, in world units.
     */
    float near_plane_{0.5f};

    /**
     * @brief Farthest shadow caster distance, limited by a local light's positive distance.
     */
    float far_plane_{500.0f};

    /**
     * @brief Signed offset added to the receiver's normalized depth.
     */
    float bias_{};

    /**
     * @brief Receiver offset along its geometric normal, in world units.
     */
    float normal_bias_{};

    /**
     * @brief Filter radius in texels. Set to zero for a single hard shadow sample.
     */
    float radius_{1.0f};

    /**
     * @brief Strength of shadow attenuation, between zero and one.
     */
    float intensity_{1.0f};
};

}  // namespace XOS::Nerion
#endif
