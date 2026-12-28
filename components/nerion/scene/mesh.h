/**
 * @file mesh.h
 * @brief Scene node that draws shared geometry with per-node material settings.
 */

#ifndef NXR_SCENE_MESH_H
#define NXR_SCENE_MESH_H

#include "geometry.h"
#include "material/surface.h"
#include "morph-weights.h"
#include "object-3d.h"
#include "skin.h"

#include <concepts>
#include <optional>
#include <string_view>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Scene node that draws shared geometry with per-node material settings.
 */
class Mesh : public Object3D {
public:

    /**
     * @brief Create a mesh from a valid geometry. The default material draws it unlit in white.
     * @param geometry Shared triangle geometry.
     * @param material Surface material evaluated for this mesh.
     */
    explicit Mesh(std::shared_ptr<const Geometry> geometry, const MeshMaterial& material = {});

    /**
     * @brief Create a mesh by transferring a temporary material into the new node.
     */
    Mesh(std::shared_ptr<const Geometry> geometry, MeshMaterial&& material);

    /**
     * @brief Create a mesh whose material edits are shared with other owners of the handle.
     * @param geometry Shared triangles.
     * @param material Nonempty material handle. Edit it between submissions.
     */
    template <std::same_as<std::shared_ptr<MeshMaterial>> Material>
    Mesh(std::shared_ptr<const Geometry> geometry, const Material& material)
        : Mesh(std::move(geometry)) {
        SetMaterial(material);
    }

    /**
     * @brief Borrow the current geometry handle. Copy it to retain an older vertex snapshot.
     */
    [[nodiscard]] const std::shared_ptr<const Geometry>& GetGeometry() const noexcept {
        return geometry_;
    }

    /**
     * @brief Replace the mesh geometry before the next scene submission.
     * @param geometry Valid shared triangles with any new indices and vertex streams.
     * @details A new geometry starts with neutral Morph weights. Existing materials and object
     * settings stay attached. A compatible skin binding is retained for skinned triangles.
     * @throws std::invalid_argument For missing triangles or incompatible geometry and skin.
     */
    void SetGeometry(std::shared_ptr<const Geometry> geometry);

    /**
     * @brief Replace this mesh's targets without modifying other instances of the geometry.
     * @param targets New channels in base vertex order, or {} to clear the channels.
     * @details Starts a fresh neutral pose. Rebind any animation tracks targeting the old weights.
     *          Validation failures preserve both the geometry and the current pose.
     */
    void SetMorphTargets(std::span<const MorphTarget> targets);

    /**
     * @brief Replace consecutive vertex attributes without changing connectivity.
     * @param vertices Finite replacement attributes, copied before the call returns.
     * @param first Zero-based index of the first vertex to replace.
     * @details For example, copy GetGeometry()->Vertices()[i], edit its position or normal, then
     * call SetVertices(std::span{&vertex, 1}, i). Other meshes keep their original geometry.
     * @throws std::out_of_range If the replacement exceeds the current vertex array.
     * @throws std::invalid_argument If the vertex data or the resulting geometry is invalid.
     */
    void SetVertices(std::span<const Vertex> vertices, std::size_t first = 0);

    /**
     * @brief Use one material over the entire mesh draw range.
     * @param material New surface settings copied before the existing material is released.
     * @details Clears per-group materials. Edit GetMaterial() between submissions.
     */
    void SetMaterial(const MeshMaterial& material);

    /**
     * @brief Use a shared material so callers can edit it for every mesh referencing the handle.
     * @param material Nonempty shared surface to use over the mesh's draw range.
     * @throws std::invalid_argument For an empty material handle.
     */
    void SetMaterial(const std::shared_ptr<MeshMaterial>& material);

    /** @brief Exchange temporary drawing bindings without modifying the authored material. */
    void SwapMaterialBindings(
        std::shared_ptr<MeshMaterial>& shared, std::vector<MeshMaterial>& groups) noexcept {
        shared_material_.swap(shared);
        materials_.swap(groups);
    }

    /**
     * @brief Borrow the active single material for editing before the next submission.
     * @return Shared material when assigned, otherwise the mesh's local material.
     */
    [[nodiscard]] MeshMaterial& GetMaterial() noexcept {
        return shared_material_ ? *shared_material_ : material_;
    }

    /**
     * @brief Borrow the active single material without changing it.
     * @return Shared material when assigned, otherwise the mesh's local material.
     */
    [[nodiscard]] const MeshMaterial& GetMaterial() const noexcept {
        return shared_material_ ? *shared_material_ : material_;
    }

    /**
     * @brief Return the target index for an authoring name, or an empty result.
     */
    [[nodiscard]] std::optional<std::size_t> GetMorphTargetIndex(
        std::string_view name) const noexcept;

    /**
     * @brief Change one target's relative weight for this mesh instance.
     */
    void SetMorphWeight(std::size_t target, float weight);

    /**
     * @brief Set the first target with the supplied name, for example SetMorphWeight("Smile", 1).
     * @param name Case-sensitive channel name from the asset or authored geometry.
     * @param weight Finite influence. Negative values and extrapolation are allowed.
     * @throws std::out_of_range If no channel has this name.
     */
    void SetMorphWeight(std::string_view name, float weight);

    /**
     * @brief Borrow the animatable state shared only by the primitives of this instance.
     */
    [[nodiscard]] const std::shared_ptr<MorphWeights>& GetMorphWeights() const noexcept {
        return morph_weights_;
    }

    /**
     * @brief Share weights with another primitive with the same target count.
     */
    void SetMorphWeights(const std::shared_ptr<MorphWeights>& weights);

    /**
     * @brief Mesh-owned material used when no shared material has been assigned.
     */
    MeshMaterial material_;

    /**
     * @brief Assign materials by Geometry::AddGroup slot when this array is populated.
     * @details Missing or hidden slots draw nothing. Clear the vector to use material_ over the
     * ordinary draw range again. All groups use this mesh's pose and its existing vertex data.
     */
    std::vector<MeshMaterial> materials_;

    /**
     * @brief Joint binding for a geometry containing skin vertices.
     */
    std::shared_ptr<const Skin> skin_;

protected:

    /**
     * @brief Check additional geometry requirements before publishing an edit or replacement.
     * @param geometry Candidate immutable snapshot, including any newly computed bounds.
     * @throws std::invalid_argument If the geometry cannot be rendered by this type of mesh.
     */
    virtual void ValidateGeometry(const Geometry& geometry) const;

private:

    /**
     * @brief Release subclass state tied to the previous geometry's target order.
     */
    virtual void OnGeometryReplaced() noexcept;

    /**
     * @brief Immutable triangles shared with other instances.
     */
    std::shared_ptr<const Geometry> geometry_;

    /**
     * @brief Optional shared single material, read into immutable draw snapshots at submission.
     */
    std::shared_ptr<MeshMaterial> shared_material_;

    /**
     * @brief Instance-local influences, absent for ordinary geometry.
     */
    std::shared_ptr<MorphWeights> morph_weights_;
};

}  // namespace XOS::Nerion
#endif
