/**
 * @file scene-raster.h
 * @brief Record one beauty raster sample and its optional glass backdrop.
 */

#ifndef NXR_RENDER_ADAPTER_SCENE_RASTER_H
#define NXR_RENDER_ADAPTER_SCENE_RASTER_H

namespace XOS::Nerion::Detail {

struct DrawPass;
struct Frame;

/**
 * @brief Record a scene raster pass and prepare its double-sided transmission input when needed.
 * @param frame Submission containing the draw packets and their attachment indices.
 * @param pass Beauty draw prepared for the current camera, sample offset and extent.
 */
void AppendSceneRaster(Frame& frame, const DrawPass& pass);

}  // namespace XOS::Nerion::Detail
#endif
