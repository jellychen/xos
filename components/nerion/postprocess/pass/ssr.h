/**
 * @file ssr.h
 * @brief Scheduling for the standalone screen-space reflection effect.
 */

#ifndef NXR_POSTPROCESS_PASS_SSR_H
#define NXR_POSTPROCESS_PASS_SSR_H

#include "../ssr-options.h"

#include <optional>

namespace XOS::Nerion::Detail {

struct Frame;
struct OcclusionGuide;
struct SsrSelection;

/**
 * @brief Check reflection tracing and output settings before they reach the GPU.
 * @param options User-supplied reflection controls.
 * @throws std::invalid_argument For invalid distances, opacity, scale, or output mode.
 */
void ValidateSsr(const SsrOptions& options);

/**
 * @brief Find the receiver texture captured with the View being composed.
 * @param guide Retained meshes and their optional receiver masks.
 * @param options Requested receiver identities.
 * @return Matching mask valid for the lifetime of the guide, or null before a View update.
 */
[[nodiscard]] const SsrSelection* FindSsrSelection(
    const OcclusionGuide& guide,
    const SsrOptions&     options);

/**
 * @brief Record reflection and diagnostic operations with reusable scratch targets.
 * @param frame Submission holding the source and destination images.
 * @param source Working SceneView color for both ray sampling and layer composition.
 * @param target Distinct result consumed by the next stack element.
 * @param radiance Current color or previous accepted composite sampled by the reflection ray.
 * @param guide Retained centered mesh normals and depth from this View.
 * @param options Validated controls selecting the stages that run.
 * @param selection Prepared receiver mask or null for an unrestricted trace.
 * @param nextHistory Optional destination for the bounced composite during a diagnostic output.
 */
void AppendSsr(
    Frame&                  frame,
    unsigned                source,
    unsigned                target,
    unsigned                radiance,
    const OcclusionGuide&   guide,
    const SsrOptions&       options,
    const SsrSelection*     selection,
    std::optional<unsigned> nextHistory);

}  // namespace XOS::Nerion::Detail
#endif
