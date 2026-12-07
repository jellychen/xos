/**
 * @file ssao.h
 * @brief Frame operations for the mesh-normal, SSAO gather and blur stages.
 */

#ifndef NXR_POSTPROCESS_PASS_SSAO_H
#define NXR_POSTPROCESS_PASS_SSAO_H

#include "occlusion-guide.h"
#include "../ssao-options.h"

namespace XOS::Nerion::Detail {

struct Frame;

/**
 * @brief Validate the SSAO controls before scheduling any renderer resources.
 * @param options User controls for the Three.js-style pass.
 * @throws std::invalid_argument If a control falls outside the supported range.
 */
void ValidateSsao(const SsaoOptions& options);

/**
 * @brief Gather and resolve occlusion, or publish the selected diagnostic buffer.
 * @param frame Current frame including the source and destination.
 * @param source Working color before the effect.
 * @param target Distinct resolved color attachment.
 * @param guide Retained centered geometry inputs.
 * @param options Validated pass configuration.
 */
void AppendSsao(
    Frame&             frame,
    unsigned           source,
    unsigned           target,
    const OcclusionGuide&   guide,
    const SsaoOptions& options);

}  // namespace XOS::Nerion::Detail
#endif
