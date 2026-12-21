/**
 * @file occlusion-guide.h
 * @brief Retains centered mesh normals and depth for a SceneView's occlusion stack.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_OCCLUSION_GUIDE_H
#define NXR_RENDER_POSTPROCESS_PASS_OCCLUSION_GUIDE_H

#include "depth-projection.h"
#include "ssr-selection.h"
#include "../../adapter/frame-target.h"
#include "../../scene/clip-scale.h"

#include <array>
#include <optional>
#include <vector>

namespace XOS::Nerion {

class Camera;

namespace Detail {

struct DrawPass;
struct Frame;

/**
 * @brief Geometry sampled by ambient occlusion and its diagnostic outputs.
 */
struct OcclusionGuide {
    /**
     * @brief View-space normal texture with its matching sampleable depth.
     */
    FrameTarget target_;

    /**
     * @brief Projection scale and NDC offset on each screen axis.
     */
    std::array<float, 4> projection_;

    /**
     * @brief Near and far planes and projection mode of this retained image.
     */
    DepthProjection depth_;

    /**
     * @brief View-to-world rotation (xyzw) and eye (xyz), from the retained draw's camera.
     */
    std::array<float, 7> pose_;

    /**
     * @brief Selective SSR receiver images painted with this normal and depth pair.
     */
    std::vector<SsrSelection> selections_;

    /**
     * @brief Optional geometry inputs for SSR when a ground mirror is included in beauty.
     */
    std::optional<FrameTarget> ssr_depth_{};
    std::optional<FrameTarget> ssr_normals_{};
};

/**
 * @brief Rasterize centered mesh normals, retaining matching depth for later composition.
 * @param frame Current list of attachments and render passes.
 * @param draw Scene draw range supplying geometry and deformation.
 * @param camera Projection used by the scene draw.
 * @param aspect Logical View width divided by height.
 * @param viewport Clip adjustment for the full-resolution target.
 * @param previous Earlier guide whose backing storage may be recycled.
 * @param ssrDepth Optional retained beauty depth including the ground reflector.
 * @param ambientGuide Whether another effect also needs normals including the reflector.
 * @param projectionOnly Keep only camera metadata when all guides come from external maps.
 * @return Shared normal and depth inputs for the image stack.
 */
[[nodiscard]] OcclusionGuide AppendOcclusionGuide(
    Frame&                frame,
    const DrawPass&       draw,
    const Camera&         camera,
    float                 aspect,
    ClipScale             viewport,
    const OcclusionGuide* previous,
    const FrameTarget*    ssrDepth,
    bool                  ambientGuide,
    bool                  projectionOnly = false);

/**
 * @brief Find or register a retained source of scene depth or normals.
 * @param frame Submission with earlier attachment registrations.
 * @param target Retained attachment.
 * @return Single attachment index for its native image.
 */
[[nodiscard]] unsigned AddOcclusionTarget(Frame& frame, const FrameTarget& target);

/**
 * @brief Add the retained guide to the frame once so its depth has one tracked layout.
 * @param frame Current submission including existing attachments.
 * @param guide Live normal/depth image and its projection.
 * @return Attachment index usable by both occlusion effects.
 */
[[nodiscard]] unsigned AddOcclusionGuide(Frame& frame, const OcclusionGuide& guide);

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
