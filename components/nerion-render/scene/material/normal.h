/**
 * @file normal.h
 * @brief Maps view-space surface normals to linear RGB.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_NORMAL_H
#define NXR_RENDER_SCENE_MATERIAL_NORMAL_H

#include "basic.h"
#include "normal-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Assign to a Mesh to display its normals without scene lighting.
 * @details The base material contributes opacity. Set normal or height textures, face selection
 * and flat shading through MeshNormalParameters.
 */
struct MeshNormalMaterial : MeshBasicMaterial, MeshNormalParameters {};

}  // namespace XOS::Nerion
#endif
