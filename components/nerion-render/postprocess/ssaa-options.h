/**
 * @file ssaa-options.h
 * @brief Select the sample pattern and weights used by scene supersampling.
 */

#ifndef NXR_RENDER_POSTPROCESS_SSAA_OPTIONS_H
#define NXR_RENDER_POSTPROCESS_SSAA_OPTIONS_H

namespace XOS::Nerion {

/**
 * @brief Supersampling settings for a Scene or SceneView. Pass to SetSsaa to enable the effect.
 */
struct SsaaOptions {
    /**
     * @brief Scene renders per update, from 2, 4, 8, 16 or 32. One disables supersampling.
     */
    unsigned samples_{16};

    /**
     * @brief Vary the additive weights to reduce correlated rounding error, as in Three.js.
     */
    bool unbiased_{true};
};

}  // namespace XOS::Nerion
#endif
