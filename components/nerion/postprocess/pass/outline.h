/**
 * @file outline.h
 * @brief Outline mask conversion, edge filtering and additive overlay commands.
 */

#ifndef NXR_POSTPROCESS_PASS_OUTLINE_H
#define NXR_POSTPROCESS_PASS_OUTLINE_H

#include "outline-mask.h"

#include <array>
#include <span>

namespace XOS::Nerion::Detail {

struct DrawPass;
struct Frame;

/**
 * @brief One fullscreen command in the OutlinePass plan.
 */
struct OutlinePass {
    /**
     * @brief Shader workload and interpretation of the sampled inputs.
     */
    enum class Stage {
        /**
         * @brief Compare selected and unselected depth and encode the silhouette mask.
         */
        MASK,

        /**
         * @brief Linearly resample the full mask at the reduced pixel centers.
         */
        REDUCE,

        /**
         * @brief Find edge magnitude and select the visible or hidden tint.
         */
        EDGE,

        /**
         * @brief Filter one direction with the reference OutlinePass Gaussian.
         */
        BLUR,

        /**
         * @brief Add edge color, glow and optional pattern over the image stack input.
         */
        OVERLAY,

        /**
         * @brief Detect an outer Sobel contour and blend it into the already rendered scene.
         */
        SOBEL,
    };

    /**
     * @brief Mode written to the first float of the uniform block.
     */
    Stage stage_;

    /**
     * @brief Input bindings in stage order. Inactive bindings alias the first input.
     */
    std::array<unsigned, 5> inputs_;

    /**
     * @brief Destination attachment, independent of each input.
     */
    unsigned target_;

    /**
     * @brief Mode, pass-specific scalar parameters and two optional edge colors.
     */
    std::array<float, 12> controls_;

    /**
     * @brief Override of binding four when a repeated outline pattern is supplied.
     */
    std::shared_ptr<const Texture> pattern_{};
};

/**
 * @brief Validate gains, pixel ratios and colors before publishing an outline effect.
 * @param options User-supplied outline controls.
 * @throws std::invalid_argument If an input is nonfinite or outside its allowed range.
 */
void ValidateOutline(const OutlineOptions& options);

/**
 * @brief Prepare a centered full-resolution selection mask without traversing the scene again.
 * @param frame Current submission owning scene draw packets.
 * @param draw Original scene draw range and projection.
 * @param options Shared settings for this selection.
 * @param previous Last retained mask for the same selection, when available.
 * @return Attachment and selection to publish after submitting the frame.
 */
[[nodiscard]] OutlineMask AppendOutlineMask(
    Frame&                                       frame,
    const DrawPass&                              draw,
    const std::shared_ptr<const OutlineOptions>& options,
    const OutlineMask*                           previous);

/**
 * @brief Filter a retained mask and blend the edges over the ordered stack input.
 * @param frame Current submission.
 * @param source Image from the previous post-process stage.
 * @param target Image selected for the combined result.
 * @param mask Index of the full-resolution selected mask.
 * @param options Settings controlling filtering and colors in this composition.
 */
void AppendOutline(
    Frame&                frame,
    unsigned              source,
    unsigned              target,
    unsigned              mask,
    const OutlineOptions& options);

}  // namespace XOS::Nerion::Detail
#endif
