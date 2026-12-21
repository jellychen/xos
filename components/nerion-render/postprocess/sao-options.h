/**
 * @file sao-options.h
 * @brief Controls for the Three.js SAOPass-style spiral occlusion and depth-limited blur.
 */

#ifndef NXR_RENDER_POSTPROCESS_SAO_OPTIONS_H
#define NXR_RENDER_POSTPROCESS_SAO_OPTIONS_H

namespace XOS::Nerion {

/**
 * @brief Configure scalable ambient obscurance in the post-processing stack of a SceneView.
 */
struct SaoOptions {
    /**
     * @brief Select the source image multiplied by visibility, visibility alone, or mesh normals.
     */
    enum class Output {
        /**
         * @brief Apply visibility to incoming RGB while preserving its alpha.
         */
        COMPOSITE,

        /**
         * @brief Show visibility in grayscale, including the blur when enabled.
         */
        OCCLUSION,

        /**
         * @brief Show the encoded view-space normal buffer.
         */
        NORMAL
    };

    /**
     * @brief Minimum angular contribution accepted from an occluder.
     */
    float bias_{0.5f};

    /**
     * @brief Scales the averaged occlusion term before applying it to the image.
     */
    float intensity_{0.18f};

    /**
     * @brief Positive scale for view-space sample distances.
     */
    float scale_{1};

    /**
     * @brief Radius of the seven-sample spiral, in physical pixels.
     */
    float kernel_radius_{100};

    /**
     * @brief Minimum projected separation as a fraction of the camera far distance.
     */
    float min_resolution_{0};

    /**
     * @brief Enable the separable depth-limited filter after the spiral gather.
     */
    bool blur_{true};

    /**
     * @brief Maximum taps in each blur direction, from zero through 64.
     */
    unsigned blur_radius_{8};

    /**
     * @brief Gaussian standard deviation in pixels.
     */
    float blur_standard_deviation_{4};

    /**
     * @brief Stop filtering across a depth jump greater than this fraction of the clip range.
     */
    float blur_depth_cutoff_{0.01f};

    /**
     * @brief Color or diagnostic output produced at this position in the stack.
     */
    Output output_{Output::COMPOSITE};

    /**
     * @brief Check whether the effect changes the image or requests a diagnostic.
     * @return False for an identity composite, allowing the View to skip the guide and filter.
     */
    [[nodiscard]] bool Enabled() const noexcept {
        return output_ != Output::COMPOSITE || (intensity_ > 0 && kernel_radius_ > 0);
    }
};

}  // namespace XOS::Nerion
#endif
