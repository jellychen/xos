/**
 * @file ssr-selection.h
 * @brief Retained visible-mesh mask for selective reflections.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_SSR_SELECTION_H
#define NXR_RENDER_POSTPROCESS_PASS_SSR_SELECTION_H

#include "../ssr-options.h"
#include "../../adapter/frame-target.h"

namespace XOS::Nerion::Detail {

struct DrawPass;
struct Frame;

/**
 * @brief The requested selection and its mask captured with one centered View paint.
 */
struct SsrSelection {
    /**
     * @brief Weak mesh identities used to detect unchanged selections during compose-only work.
     */
    std::optional<std::vector<std::weak_ptr<const Object3D>>> objects_;

    /**
     * @brief White where the foremost mesh is selected, black where an opaque mesh hides it.
     */
    FrameTarget target_;

    /**
     * @brief Determine whether this mask represents the same mesh selection.
     * @param options Current reflection settings with an optional mesh list.
     * @return True if both lists reference the same owners in the same order.
     */
    [[nodiscard]] bool Matches(const SsrOptions& options) const noexcept;
};

/**
 * @brief Rasterize visible selection using the centered camera, deformation and depth test.
 * @param frame Submission receiving temporary draw commands and the retained image.
 * @param scene Original draw range supplying geometry and its transformations.
 * @param options Reflection selection expressed as weak mesh references.
 * @param previous Compatible mask to reuse, or null for a new selection.
 * @return Mask that can be sampled after this submission succeeds.
 */
[[nodiscard]] SsrSelection AppendSsrSelection(
    Frame&              frame,
    const DrawPass&     scene,
    const SsrOptions&   options,
    const SsrSelection* previous);

}  // namespace XOS::Nerion::Detail
#endif
