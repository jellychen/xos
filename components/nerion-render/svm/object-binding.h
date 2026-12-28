/**
 * @file object-binding.h
 * @brief Resolve per-object uniforms while recording immutable scene draws.
 */

#ifndef NXR_RENDER_SVM_OBJECT_BINDING_H
#define NXR_RENDER_SVM_OBJECT_BINDING_H

#include "object-field.h"
#include "../core/matrix.h"

namespace XOS::Nerion {
class Geometry;
class Object3D;
class MeshMaterial;

namespace Detail {

/**
 * @brief Inspect live program operands after closure compilation.
 * @param material Compiled surface or alternate forward surface.
 * @return Required fields across channels and closure weights.
 */
[[nodiscard]] unsigned ObjectFields(const MeshMaterial& material) noexcept;

/**
 * @brief Check the published field mask without visiting programs.
 * @param material Authored material or camera override.
 * @param forward True for the raster variant, false for path tracing.
 * @return Live mask for the selected program, zero for conventional materials.
 */
[[nodiscard]] unsigned ObjectDemand(const MeshMaterial& material, bool forward) noexcept;

/**
 * @brief Bind Object Info and Vector Transform operands without changing the shared publication.
 * @param material Private snapshot after selection of the shading variant.
 * @param object Scene object owning this placement.
 * @param geometry Borrowed mesh for generated coordinates and named UVs, or null without a mesh.
 * @param model Placement transform including parent and instance transforms.
 * @param view Right-handed world-to-view matrix before projection.
 * @param instance One-based placement index, zero for ordinary objects.
 * @param forward Whether to prepare texture-backed forward storage.
 * @param occlusionDistance Scene radius in world units for paths inheriting distance.
 */
void BindObject(
    MeshMaterial&   material,
    const Object3D& object,
    const Geometry* geometry,
    const Matrix&   model,
    const Matrix&   view,
    std::size_t     instance,
    bool            forward,
    float           occlusionDistance = 10.f);

}  // namespace Detail
}  // namespace XOS::Nerion

#endif
