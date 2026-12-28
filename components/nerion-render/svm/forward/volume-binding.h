/**
 * @file volume-binding.h
 * @brief Bind camera-dependent attenuation for a homogeneous volume.
 */

#ifndef NXR_RENDER_SVM_FORWARD_VOLUME_BINDING_H
#define NXR_RENDER_SVM_FORWARD_VOLUME_BINDING_H

#include "../../core/matrix.h"

namespace XOS::Nerion {
struct GeometryBounds;
class MeshMaterial;

namespace Detail {
struct SceneLighting;
struct Draw;
class DrawMaterialPool;

/**
 * @brief Resolve camera attenuation and the single-scatter source in adjacent draws.
 * @param filter Near-boundary draw for the destination transmittance.
 * @param source Matching draw for additive in-scattering.
 * @param pool Immutable material storage for this pass.
 * @param lighting Complete light list, independent of scene insertion order.
 * @param nearPlane Distance to the camera clip plane.
 * @param selfShadow Attenuate light traveling inside the volume.
 */
void BindForwardScatter(
    Draw&                filter,
    Draw&                source,
    DrawMaterialPool&    pool,
    const SceneLighting& lighting,
    float                nearPlane,
    bool                 selfShadow);

/**
 * @brief Apply a homogeneous volume to one forward placement without mutating the graph.
 * @param material Private draw snapshot.
 * @param bounds Mesh-local geometry bounds.
 * @param model Instance transform including the parent hierarchy.
 * @param lighting View and projection geometry for the current pass.
 * @param nearPlane Distance from the eye to the camera near plane.
 * @param rigid Whether the bounds still enclose all deformed vertices.
 * @pre The draw has a standard material with an attached medium.
 */
void BindForwardVolume(
    MeshMaterial&         material,
    const GeometryBounds* bounds,
    const Matrix&         model,
    const SceneLighting&  lighting,
    float                 nearPlane,
    bool                  rigid);

}
}

#endif
