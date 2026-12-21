/**
 * @file ssao-options.h
 * @brief Controls for the Three.js SSAOPass-style image effect.
 */

#ifndef NXR_RENDER_POSTPROCESS_SSAO_OPTIONS_H
#define NXR_RENDER_POSTPROCESS_SSAO_OPTIONS_H

namespace XOS::Nerion {

/**
 * @brief Configure an SSAO pass in the post-processing stack of a 3D SceneView.
 */
struct SsaoOptions {
    /**
     * @brief Select the combined image or a diagnostic buffer.
     */
    enum class Output {
        /**
         * @brief Multiply the source RGB by blurred visibility, preserving source alpha.
         */
        COMPOSITE,

        /**
         * @brief Show the unfiltered visibility estimate as grayscale.
         */
        RAW,

        /**
         * @brief Show visibility after the reference five-by-five box filter.
         */
        BLUR,

        /**
         * @brief Show inverse linear camera depth in grayscale.
         */
        DEPTH,

        /**
         * @brief Show view-space mesh normals encoded in RGB.
         */
        NORMAL
    };

    /**
     * @brief Sample radius in camera-space units.
     */
    float kernel_radius_{8};

    /**
     * @brief Strict lower and upper bounds on normalized linear depth separation.
     */
    float min_distance_{0.005f};
    float max_distance_{0.1f};

    /**
     * @brief Number of deterministic hemisphere samples, between 1 and 64.
     */
    unsigned kernel_size_{32};

    /**
     * @brief The image produced at this point in the stack.
     */
    Output output_{Output::COMPOSITE};
};

}  // namespace XOS::Nerion
#endif
