/**
 * @file reflector-depth-fade.h
 * @brief Depth and grazing-angle controls for blended planar mirrors.
 */

#ifndef NXR_RENDER_RENDERABLE_REFLECTOR_DEPTH_FADE_H
#define NXR_RENDER_RENDERABLE_REFLECTOR_DEPTH_FADE_H

namespace XOS::Nerion {

/**
 * @brief Blend a mirror over the view, using the reflected surface's distance from its plane.
 */
struct ReflectorDepthFade {
    /**
     * @brief Maximum reflected height in world units. More distant surfaces are discarded.
     */
    float max_distance_{180};

    /**
     * @brief Reflection contribution before distance, camera angle and object opacity.
     */
    float opacity_{0.5f};

    /**
     * @brief Smooth the reflection to zero with squared attenuation as height increases.
     */
    bool distance_attenuation_{true};

    /**
     * @brief Fade toward zero when the camera looks straight at the mirror from its center.
     */
    bool fresnel_{true};
};

}  // namespace XOS::Nerion
#endif
