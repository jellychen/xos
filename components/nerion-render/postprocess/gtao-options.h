/**
 * @file gtao-options.h
 * @brief Ground-truth ambient occlusion and Poisson denoiser controls for a SceneView.
 */

#ifndef NXR_RENDER_POSTPROCESS_GTAO_OPTIONS_H
#define NXR_RENDER_POSTPROCESS_GTAO_OPTIONS_H

#include "../scene/scene-bounds.h"

#include <memory>
#include <optional>

namespace XOS::Nerion {

class Texture;

/**
 * @brief Configure the ground-truth horizon integral and depth-aware Poisson filter.
 * @see PostEffect::Gtao
 */
struct GtaoOptions {
    /**
     * @brief Supply matching top-down linear maps instead of rendering a geometry guide.
     * @param depth Red contains device depth from zero at near to one at far.
     * @param normal RGB encodes view-space normal times 0.5 plus 0.5, with opaque alpha.
     * @details Both maps must match the View raster and camera. Pass two null pointers
     * to restore automatic geometry. Configure before constructing PostEffect::Gtao.
     */
    GtaoOptions& SetGBuffer(
        const std::shared_ptr<const Texture>& depth,
        const std::shared_ptr<const Texture>& normal) noexcept {
        depth_texture_  = depth;
        normal_texture_ = normal;
        return *this;
    }

    /**
     * @brief Select a composited or diagnostic output for this position in the stack.
     */
    enum class Output {
        /**
         * @brief Multiply the incoming color by denoised visibility, preserving alpha.
         */
        COMPOSITE,
        /**
         * @brief Show the unfiltered visibility as grayscale.
         */
        OCCLUSION,
        /**
         * @brief Show the Poisson-filtered visibility as grayscale.
         */
        DENOISE,
        /**
         * @brief Show inverted linear depth, white at the near plane.
         */
        DEPTH,
        /**
         * @brief Show view-space mesh normals encoded in RGB.
         */
        NORMAL,
        /**
         * @brief Disable sampling and pass the incoming color through.
         */
        OFF,
    };

    /**
     * @brief Search radius in view units, or in units of 100 pixels in screen-radius mode.
     */
    float radius_{0.25f};

    /**
     * @brief Positive exponent controlling the radial spacing of horizon samples.
     */
    float distance_exponent_{1};

    /**
     * @brief Maximum view-space depth separation accepted as an occluder.
     */
    float thickness_{1};

    /**
     * @brief Amount of distance attenuation, from zero through one.
     */
    float distance_falloff_{1};

    /**
     * @brief Positive exponent applied to the integrated visibility.
     */
    float scale_{1};

    /**
     * @brief Requested gather samples, from one through 64, rounded up by slice count.
     */
    unsigned samples_{16};

    /**
     * @brief Scale the radius with projected pixel size at the center depth.
     */
    bool screen_space_radius_{false};

    /**
     * @brief Mix between unoccluded and fully occluded scene color, from zero through one.
     */
    float blend_intensity_{1};

    /**
     * @brief Positive luminance-difference cutoff used by the Poisson filter.
     */
    float denoise_luma_phi_{10};

    /**
     * @brief Positive neighbor plane-distance cutoff in view units.
     */
    float denoise_depth_phi_{2};

    /**
     * @brief Nonnegative exponent controlling normal similarity in the filter.
     */
    float denoise_normal_phi_{3};

    /**
     * @brief Radius of the Poisson filter in physical pixels, with zero bypassing the filter.
     */
    float denoise_radius_{8};

    /**
     * @brief Number of turns in the Poisson sampling pattern.
     */
    float denoise_rings_{2};

    /**
     * @brief Positive exponent shaping the radial distribution of Poisson taps.
     */
    float denoise_radius_exponent_{1};

    /**
     * @brief Number of Poisson taps, from one through 64.
     */
    unsigned denoise_samples_{16};

    /**
     * @brief Optional world-space clip box. Visibility fades to white over one search radius.
     */
    std::optional<SceneBounds> clip_box_;

    /**
     * @brief Diagnostic mode or normal color composition.
     */
    Output output_{Output::COMPOSITE};

    /**
     * @brief Determine whether the stack should prepare a mesh guide for this effect.
     * @return True for diagnostics and composites with nonzero blending.
     */
    [[nodiscard]] bool Enabled() const noexcept {
        return output_ != Output::OFF && (output_ != Output::COMPOSITE || blend_intensity_ > 0);
    }

    /**
     * @brief Optional immutable depth image, preferably RGBA16F.
     */
    std::shared_ptr<const Texture> depth_texture_;

    /**
     * @brief Optional immutable view-space normal image paired with depth_texture_.
     */
    std::shared_ptr<const Texture> normal_texture_;
};

}  // namespace XOS::Nerion
#endif
