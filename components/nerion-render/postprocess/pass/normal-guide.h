/**
 * @file normal-guide.h
 * @brief Encodes triangle mesh normals using the shared view-space normal material.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_NORMAL_GUIDE_H
#define NXR_RENDER_POSTPROCESS_PASS_NORMAL_GUIDE_H

#include "../../core/color.h"

namespace XOS::Nerion::Detail {

struct DrawPass;
struct Frame;

/**
 * @brief Rasterize a scene's triangles as view-space normals, without lights or transparency.
 * @param frame Mutable submission with original geometry and native attachments.
 * @param scene Full or reduced scene draw range supplying transforms and deformation.
 * @param target Destination with the same viewport extent as the supplied draw range.
 * @param clear Clear color behind the meshes, expressed as linear values.
 * @param omitDepthMirrors Hide the specialized ground reflectors from the SSR normal override.
 */
void AppendNormalGuide(
    Frame&          frame,
    const DrawPass& scene,
    unsigned        target,
    Color           clear,
    bool            omitDepthMirrors = false);

}  // namespace XOS::Nerion::Detail
#endif
