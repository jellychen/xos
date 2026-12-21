/**
 * @file toon.h
 * @brief Banded diffuse material for the mesh rendering pipeline.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_TOON_H
#define NXR_RENDER_SCENE_MATERIAL_TOON_H

#include "basic.h"
#include "toon-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Set an optional gradient_map_ and assign this material to a Mesh.
 * @details The ramp shapes direct lights. Shadows, ambient lights and baked irradiance
 *          retain their own controls.
 */
struct MeshToonMaterial : MeshBasicMaterial, MeshToonParameters {};

}  // namespace XOS::Nerion
#endif
