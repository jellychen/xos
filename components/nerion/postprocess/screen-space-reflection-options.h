/**
 * @file screen-space-reflection-options.h
 * @brief Controls opaque screen-space specular reflection for one SceneView.
 */

#ifndef NXR_POSTPROCESS_SCREEN_SPACE_REFLECTION_OPTIONS_H
#define NXR_POSTPROCESS_SCREEN_SPACE_REFLECTION_OPTIONS_H

namespace XOS::Nerion {

/**
 * @brief Pass to SceneView::SetScreenSpaceReflections to trace visible opaque geometry.
 */
struct ScreenSpaceReflectionOptions {
    /**
     * @brief Maximum distance traveled by a reflected ray, in scene world units.
     */
    float max_distance_{12.0f};

    /**
     * @brief Maximum assumed thickness behind each camera-visible surface, in world units.
     */
    float thickness_{0.16f};

    /**
     * @brief Weight of a fully confident hit when replacing environment specular, from 0 to 1.
     */
    float strength_{1.0f};

    /**
     * @brief Cap full-resolution depth samples along each reflected ray, from 8 to 64.
     */
    unsigned max_steps_{32};
};

}  // namespace XOS::Nerion
#endif
