/**
 * @file depth.h
 * @brief Grayscale camera depth and packed depth output for a mesh.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_DEPTH_H
#define NXR_RENDER_SCENE_MATERIAL_DEPTH_H

#include "basic.h"
#include "depth-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Assign to a Mesh to render its camera-space projection depth in place of surface color.
 * @details The default shows inverted raster depth. Packed modes carry data in their color
 * channels. Render those into a linear RGBA8 SceneView and use a Save checkpoint for readback.
 * The base map's alpha, the opacity map's green channel, and the cutout threshold determine
 * which fragments are recorded. Skin, Morph, displacement and wireframes use mesh geometry.
 */
struct MeshDepthMaterial : MeshBasicMaterial, MeshDepthParameters {};

}  // namespace XOS::Nerion
#endif
