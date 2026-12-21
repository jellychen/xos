/**
 * @file taa-options.h
 * @brief Controls progressive scene supersampling for static shots.
 */

#ifndef NXR_RENDER_POSTPROCESS_TAA_OPTIONS_H
#define NXR_RENDER_POSTPROCESS_TAA_OPTIONS_H

namespace XOS::Nerion {

/**
 * @brief Enable Three.js-style progressive sampling with Scene::SetTaa or SceneView::SetTaa.
 */
struct TaaOptions {
    /**
     * @brief Number of samples per update. Choose 1, 2, 4, 8, 16 or 32.
     */
    unsigned samples_per_frame_{1};

    /**
     * @brief Collect up to 32 samples over successive updates. False uses per-update SSAA.
     */
    bool accumulate_{true};

    /**
     * @brief Vary the weights of the initial or standalone SSAA image to reduce rounding bias.
     */
    bool unbiased_{true};
};

}  // namespace XOS::Nerion
#endif
