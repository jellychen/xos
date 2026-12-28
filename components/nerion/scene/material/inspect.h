/**
 * @file inspect.h
 * @brief Neutral solid shading for inspecting models in the editor.
 */

#ifndef NXR_SCENE_MATERIAL_INSPECT_H
#define NXR_SCENE_MATERIAL_INSPECT_H

#include "basic.h"
#include "inspect-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Show the shape of a mesh under four fixed view-space lights.
 * @details Use MeshInspectMaterial{} directly on a Mesh, or assign a shared MeshMaterial
 * to Scene::override_material_ for a temporary solid view. Set flat_shaded_ to false to
 * follow the mesh's interpolated normals. Normal, bump and displacement maps are optional.
 */
struct MeshInspectMaterial : MeshBasicMaterial, MeshInspectParameters {
    /**
     * @brief Start with a neutral gray surface that reveals both sides of each polygon.
     */
    MeshInspectMaterial() {
        color_        = {0.8f, 0.8f, 0.8f, 1.0f};
        flat_shaded_  = true;
        double_sided_ = true;
        fog_          = false;
    }
};

/**
 * @brief Short form for assigning Inspect{} to a mesh or a scene override.
 */
using Inspect = MeshInspectMaterial;

}  // namespace XOS::Nerion

#endif
