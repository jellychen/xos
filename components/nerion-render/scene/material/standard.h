/**
 * @file standard.h
 * @brief Public metallic-roughness material passed to Mesh.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_STANDARD_H
#define NXR_RENDER_SCENE_MATERIAL_STANDARD_H

#include "basic.h"
#include "standard-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Assign color, metalness and roughness, then pass the material to a Mesh constructor.
 */
struct MeshStandardMaterial : MeshBasicMaterial, MeshStandardParameters {};

}  // namespace XOS::Nerion
#endif
