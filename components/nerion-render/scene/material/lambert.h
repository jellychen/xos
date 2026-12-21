/**
 * @file lambert.h
 * @brief Public diffuse-only material passed to Mesh.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_LAMBERT_H
#define NXR_RENDER_SCENE_MATERIAL_LAMBERT_H

#include "basic.h"
#include "lambert-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Set the tint and optional textures, then pass the material to a Mesh constructor.
 * @details The surface reflects scene lights and baked irradiance without a specular lobe.
 */
struct MeshLambertMaterial : MeshBasicMaterial, MeshLambertParameters {};

}  // namespace XOS::Nerion
#endif
