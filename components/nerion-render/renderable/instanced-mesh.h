/**
 * @file instanced-mesh.h
 * @brief Multiple local placements of one mesh, with a shared geometry and material.
 */

#ifndef NXR_RENDER_RENDERABLE_INSTANCED_MESH_H
#define NXR_RENDER_RENDERABLE_INSTANCED_MESH_H

#include "../scene/mesh.h"
#include "instance-data.h"

#include <map>

namespace XOS::Nerion {

/**
 * @brief Place one triangle primitive many times under one scene node.
 * @details Set matrices and colors before adding the mesh to a scene or between frames.
 * Child objects, transforms, visibility, opacity and layers use the owning mesh as their parent.
 */
class InstancedMesh final : public Mesh {
public:

    /**
     * @brief Create a fixed number of writable identity placements.
     * @param geometry Shared triangle data drawn by each active slot.
     * @param material Shared material evaluated with each slot's RGB multiplier.
     * @param count Initial number of allocated and visible instances, possibly zero.
     */
    InstancedMesh(
        const std::shared_ptr<const Geometry>& geometry,
        const MeshMaterial&                    material,
        std::size_t                            count);

    /**
     * @brief Create a mesh over a supplied placement array.
     * @param geometry Shared triangle geometry.
     * @param material Common shading settings for all of its placements.
     * @param data Validated shared instances. Editing this mesh detaches its own slots.
     * @throws std::invalid_argument If data is empty or geometry does not use triangles.
     */
    InstancedMesh(
        const std::shared_ptr<const Geometry>& geometry,
        const MeshMaterial&                    material,
        const std::shared_ptr<InstanceData>&   data);

    /**
     * @brief Choose how many placements from the beginning of the array are drawn.
     * @param count Number of active placements, from zero through the allocated capacity.
     * @throws std::out_of_range If count exceeds the original capacity.
     */
    void SetCount(std::size_t count);

    /**
     * @brief Return the current number of active instance slots.
     */
    [[nodiscard]] std::size_t Count() const noexcept {
        return count_;
    }

    /**
     * @brief Return the number of allocated slots available to edit or draw.
     */
    [[nodiscard]] std::size_t Capacity() const noexcept {
        return data_->Instances().size();
    }

    /**
     * @brief Borrow the active prefix for frame planning, valid until the next mesh edit.
     * @return Local matrices and RGB multipliers in draw order.
     */
    [[nodiscard]] std::span<const MeshInstance> Instances() const noexcept {
        return data_->Instances().first(count_);
    }

    /**
     * @brief Look up an optional imported attribute for this mesh.
     * @param name File-defined semantic including its leading underscore.
     * @return Borrowed immutable instance data or null when the semantic is absent.
     */
    [[nodiscard]] const InstanceAttribute* Attribute(std::string_view name) const noexcept {
        return data_->Attribute(name);
    }

    /**
     * @brief Replace the matrix of one allocated slot before the next render.
     * @param index Zero-based capacity index, including inactive slots.
     * @param matrix Finite column-major affine matrix in mesh-local space.
     * @throws std::out_of_range If index is outside the capacity.
     * @throws std::invalid_argument If the matrix is nonfinite or non-affine.
     */
    void SetMatrixAt(std::size_t index, const std::array<float, 16>& matrix);

    /**
     * @brief Replace consecutive matrices in one edit, preserving colors and Morph weights.
     * @param matrices Borrowed column-major affine matrices in mesh-local space.
     * @param first First capacity index to replace, zero by default.
     * @details Build the next matrices in an application-owned array and call SetMatrices()
     * before rendering. A failed validation leaves every slot unchanged.
     * @throws std::out_of_range If the range exceeds the allocated capacity.
     * @throws std::invalid_argument If any matrix is nonfinite or non-affine.
     */
    void SetMatrices(std::span<const std::array<float, 16>> matrices, std::size_t first = 0);

    /**
     * @brief Move consecutive instances without changing their orientation, scale or tint.
     * @param translations Local-space XYZ positions, borrowed until this call returns.
     * @param first First capacity index to move, zero by default.
     * @details Call SetTranslations(positions) before submitting the next frame when only
     * the local origins change. Morph weights remain associated with their original slots.
     * @throws std::out_of_range If the range exceeds the allocated capacity.
     * @throws std::invalid_argument If any component is nonfinite. No positions are changed.
     */
    void SetTranslations(std::span<const Vec3> translations, std::size_t first = 0);

    /**
     * @brief Read the local transform of one allocated slot.
     * @param index Zero-based capacity index.
     * @return Independent copy of the column-major matrix.
     */
    [[nodiscard]] std::array<float, 16> GetMatrixAt(std::size_t index) const;

    /**
     * @brief Set the linear RGB multiplier of an allocated slot.
     * @param index Zero-based capacity index.
     * @param color Finite RGB multiplier. Alpha and material opacity remain separate.
     */
    void SetColorAt(std::size_t index, Vec3 color);

    /**
     * @brief Edit properties for a single placement without changing its siblings.
     * @param index Zero-based capacity index.
     * @return Values overriding the object's instancer attributes.
     * @throws std::out_of_range For an invalid slot.
     */
    [[nodiscard]] MaterialAttributes& AttributesAt(std::size_t index);

    /**
     * @brief Find instance properties without allocating storage.
     * @param index Zero-based capacity index.
     * @return Borrowed attributes or null if none were authored.
     */
    [[nodiscard]] const MaterialAttributes* FindAttributesAt(std::size_t index) const noexcept;

    /**
     * @brief Get the RGB multiplier of an allocated slot.
     * @param index Zero-based capacity index.
     * @return Current linear RGB modulation.
     */
    [[nodiscard]] Vec3 GetColorAt(std::size_t index) const;

    /**
     * @brief Set one placement's full set of morph weights in geometry target order.
     * @param index Capacity index, including inactive slots.
     * @param weights Finite weights, one per target. Negative values extrapolate.
     * @throws std::out_of_range If index exceeds the allocated slots.
     * @throws std::invalid_argument If the weights are nonfinite or the target count differs.
     */
    void SetMorphAt(std::size_t index, std::span<const float> weights);

    /**
     * @brief Copy the current resolved morph weights of a source mesh to one placement.
     * @param index Capacity index to edit.
     * @param source Mesh using the same geometry and target order.
     */
    void SetMorphAt(std::size_t index, const Mesh& source);

    /**
     * @brief Borrow effective weights until the next edit to the placement or mesh weights.
     * @param index Capacity index, including inactive slots.
     * @return Explicit slot weights or the mesh's resolved weights when the slot inherits them.
     * @throws std::out_of_range If index exceeds the allocated slots.
     */
    [[nodiscard]] std::span<const float> GetMorphAt(std::size_t index) const;

    /**
     * @brief Restore this placement's inherited mesh-level morph weights.
     * @param index Capacity index to reset.
     * @throws std::out_of_range If index exceeds the allocated slots.
     */
    void ClearMorphAt(std::size_t index);

private:

    friend class Detail::InstanceCulling;
    friend class BatchedMesh;

    /**
     * @brief Detach storage if shared, then replace one validated slot.
     * @param index Previously checked array index.
     * @param instance Candidate slot to validate and publish.
     */
    void SetInstance(std::size_t index, const MeshInstance& instance);

    /**
     * @brief Forget overrides tied to the replaced geometry's Morph target order.
     */
    void OnGeometryReplaced() noexcept override;

    /**
     * @brief Validated placement data retained until this node changes its own copy.
     */
    std::shared_ptr<InstanceData> data_;

    /**
     * @brief Number of active leading entries in the allocated array.
     */
    std::size_t count_;

    /**
     * @brief Explicit coefficients in slot order, allowing a single merge with visible ranges.
     */
    std::map<std::size_t, MorphWeights> morph_overrides_;

    /**
     * @brief Only edited placements own property storage.
     */
    std::map<std::size_t, MaterialAttributes> attributes_by_instance_;
};

}  // namespace XOS::Nerion
#endif
