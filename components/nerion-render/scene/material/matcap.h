/**
 * @file matcap.h
 * @brief Baked material shading that follows the camera's view of the surface.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_MATCAP_H
#define NXR_RENDER_SCENE_MATERIAL_MATCAP_H

#include "basic.h"
#include "matcap-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Assign to a Mesh to multiply its base color by an image of a lit material sphere.
 * @details Set matcap_ to the material capture and assign optional normal, height, and opacity
 *          maps. The mesh can cast shadows onto scene-lit materials.
 */
struct MeshMatcapMaterial : MeshBasicMaterial, MeshMatcapParameters {};

}  // namespace XOS::Nerion
#endif
