/**
 * @file stack.h
 * @brief Plans an ordered chain of fullscreen passes with bounded scratch storage.
 */

#ifndef NXR_RENDER_POSTPROCESS_STACK_H
#define NXR_RENDER_POSTPROCESS_STACK_H

#include "post-effect.h"
#include "pass/depth-projection.h"

#include <optional>
#include <span>

namespace XOS::Nerion::Detail {

struct Frame;
struct OutlineMask;
struct OcclusionGuide;
class TemporalStack;
class PostMask;
class SavedTargets;

/**
 * @brief Run effects in order, reusing transient attachments by extent and format.
 * @param frame Frame being planned, including the source target.
 * @param source Index of the completed input image.
 * @param effects Ordered stack to apply to the image.
 * @param mask Coverage scoped to this stack, including across explicit output conversion.
 * @param saved Retained GPU snapshots shared by the renderer's effect stacks.
 * @param finalTarget Optional destination for the last pass.
 * @param history Scoped temporal history for this stack.
 * @param preview Record a snapshot pass without changing the temporal images.
 * @param projection Camera that produced the original input, when it is a SceneView.
 * @param outlines Retained geometry masks from the same scene update as the color image.
 * @param occlusion Retained centered normal and depth guide, when requested by the View.
 * @param srgb Whether this stack receives already encoded sRGB color.
 * @return Index of the last produced image, or source for an empty stack.
 * @note Schedule consumption of the result before appending an unrelated stack.
 */
[[nodiscard]] unsigned AppendPostEffects(
    Frame&                         frame,
    unsigned                       source,
    std::span<const PostEffect>    effects,
    PostMask&                      mask,
    SavedTargets&                  saved,
    std::optional<unsigned>        finalTarget = std::nullopt,
    TemporalStack*                 history     = nullptr,
    bool                           preview     = false,
    std::optional<DepthProjection> projection  = std::nullopt,
    std::span<const OutlineMask>   outlines    = {},
    const OcclusionGuide*          occlusion   = nullptr,
    bool                           srgb        = false);

}  // namespace XOS::Nerion::Detail
#endif
