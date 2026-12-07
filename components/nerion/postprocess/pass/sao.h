/**
 * @file sao.h
 * @brief Planning for spiral SAO, separable depth-limited blur and color resolve.
 */

#ifndef NXR_POSTPROCESS_PASS_SAO_H
#define NXR_POSTPROCESS_PASS_SAO_H

#include "../sao-options.h"

namespace XOS::Nerion::Detail {

struct Frame;
struct OcclusionGuide;

/**
 * @brief Check the SAO sample range, spiral and blur controls.
 * @param options User-provided settings.
 * @throws std::invalid_argument If a value is outside the supported range.
 */
void ValidateSao(const SaoOptions& options);

/**
 * @brief Schedule SAO over the retained View guide at the current stack position.
 * @param frame Submission with drawable content, color and geometry.
 * @param source Input color from the preceding stack stage.
 * @param target Output image for the configured result.
 * @param guide Centered matching mesh normals and depth.
 * @param options Validated spiral, blur and output settings.
 */
void AppendSao(
    Frame&                frame,
    unsigned              source,
    unsigned              target,
    const OcclusionGuide& guide,
    const SaoOptions&     options);

}  // namespace XOS::Nerion::Detail
#endif
