/**
 * @file gtao.h
 * @brief Planning entry points for GTAO and its shared geometry inputs.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_GTAO_H
#define NXR_RENDER_POSTPROCESS_PASS_GTAO_H

#include "../gtao-options.h"

namespace XOS::Nerion::Detail {

struct Frame;
struct OcclusionGuide;

/**
 * @brief Schedule the selected GTAO stages and reuse free image-stack attachments.
 * @param frame Submission holding the current image and temporary targets.
 * @param source Current scene color before applying the effect.
 * @param target Distinct destination for the composite or diagnostic result.
 * @param guide Mesh normals and native depth from the same scene and camera.
 * @param options Validated settings stored with the image effect.
 */
void AppendGtao(
    Frame&                frame,
    unsigned              source,
    unsigned              target,
    const OcclusionGuide& guide,
    const GtaoOptions&    options);

}  // namespace XOS::Nerion::Detail
#endif
