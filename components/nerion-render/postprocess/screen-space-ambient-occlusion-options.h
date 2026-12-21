/**
 * @file screen-space-ambient-occlusion-options.h
 * @brief Controls contact occlusion of ambient and environment lighting in a scene.
 */

#ifndef NXR_RENDER_POSTPROCESS_SCREEN_SPACE_AMBIENT_OCCLUSION_OPTIONS_H
#define NXR_RENDER_POSTPROCESS_SCREEN_SPACE_AMBIENT_OCCLUSION_OPTIONS_H

namespace XOS::Nerion {

/**
 * @brief Pass to Scene::SetScreenSpaceAmbientOcclusion to darken nearby surface contacts.
 */
struct ScreenSpaceAmbientOcclusionOptions {
    /**
     * @brief Radius of the occlusion neighborhood in world units.
     */
    float radius_{0.55f};

    /**
     * @brief Minimum normal-axis separation that contributes occlusion, in world units.
     */
    float bias_{0.025f};

    /**
     * @brief Occlusion multiplier. Zero skips the passes.
     */
    float strength_{1.0f};

    /**
     * @brief Gather at half (2) or quarter (4) of each image dimension.
     */
    unsigned downsample_{2};

    /**
     * @brief Integrate cosine-weighted visibility up to each sampled depth horizon. The HIGH preset
     * enables this gather.
     */
    bool horizon_visibility_{};
};

}  // namespace XOS::Nerion
#endif
