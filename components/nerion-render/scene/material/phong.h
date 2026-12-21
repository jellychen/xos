/**
 * @file phong.h
 * @brief Public Blinn-Phong material passed to Mesh.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_PHONG_H
#define NXR_RENDER_SCENE_MATERIAL_PHONG_H

#include "basic.h"
#include "phong-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Assign color, specular and shininess, then pass the material to a Mesh constructor.
 */
struct MeshPhongMaterial : MeshBasicMaterial, MeshPhongParameters {};

}  // namespace XOS::Nerion
#endif
