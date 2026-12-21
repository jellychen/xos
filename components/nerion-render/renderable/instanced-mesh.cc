/**
 * @file instanced-mesh.cc
 * @brief Construct independent mesh placement sets and publish slot edits.
 */

#include "instanced-mesh.h"
#include "instance-bounds-index.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Create a property set only when a placement is edited.
 * @param index Slot in the allocated instance array.
 * @return Writable per-placement properties.
 * @throws std::out_of_range If index exceeds capacity.
 */
MaterialAttributes& InstancedMesh::AttributesAt(std::size_t index) {
    if (index >= Capacity()) {
        throw std::out_of_range("Instance attribute index exceeds capacity");
    }
    return attributes_by_instance_[index];
}

/**
 * @brief Borrow an edited placement's material values.
 * @param index Slot in the allocated instance array.
 * @return Properties or null for an unedited slot.
 */
const MaterialAttributes* InstancedMesh::FindAttributesAt(std::size_t index) const noexcept {
    const auto it = attributes_by_instance_.find(index);
    return it == attributes_by_instance_.end() ? nullptr : &it->second;
}

/**
 * @brief Create a mesh with default placement values.
 * @param geometry Triangle geometry to retain in the shared mesh cache.
 * @param material Material sampled independently at each placement.
 * @param count Number of active identity placements and allocated slots.
 */
InstancedMesh::InstancedMesh(
    const std::shared_ptr<const Geometry>& geometry,
    const MeshMaterial&                    material,
    std::size_t                            count)
    : InstancedMesh(geometry, material, std::make_shared<InstanceData>(count)) {
}

/**
 * @brief Make every placement inherit the replacement geometry's neutral Morph state.
 */
void InstancedMesh::OnGeometryReplaced() noexcept {
    morph_overrides_.clear();
}

/**
 * @brief Adopt a validated placement source without copying its transform bytes.
 * @param geometry Triangle geometry shared by all placements.
 * @param material Material whose base RGB is modulated at each placement.
 * @param data Fixed capacity instance array.
 */
InstancedMesh::InstancedMesh(
    const std::shared_ptr<const Geometry>& geometry,
    const MeshMaterial&                    material,
    const std::shared_ptr<InstanceData>&   data)
    : Mesh(geometry, material), data_(data), count_(data ? data->Instances().size() : 0) {
    if (!data || GetGeometry()->Topology() != PrimitiveTopology::TRIANGLES ||
        !GetGeometry()->PointVertices().empty() || !GetGeometry()->WideLineSegments().empty()) {
        throw std::invalid_argument(
            "Instanced mesh requires an instance array and triangle geometry");
    }
}

/**
 * @brief Update the drawable prefix while keeping inactive values for later use.
 * @param count Number of instances to render.
 */
void InstancedMesh::SetCount(std::size_t count) {
    if (count > Capacity()) {
        throw std::out_of_range("Instance count exceeds the allocated slots");
    }
    count_ = count;
}

/**
 * @brief Validate a whole slot before changing this node's instance source.
 * @param index Capacity index already checked by the caller.
 * @param instance Replacement for the previous matrix and color.
 */
void InstancedMesh::SetInstance(std::size_t index, const MeshInstance& instance) {
    InstanceData::Validate(instance);
    // Multi-primitive imports share authored data, but direct edits apply only to this mesh.
    if (data_.use_count() != 1) {
        data_ = std::make_shared<InstanceData>(*data_);
    }
    // Tint edits leave geometric intervals intact. Matrix edits invalidate only their own leaf.
    if (data_->bounds_ && data_->instances_[index].matrix_ != instance.matrix_) {
        data_->bounds_->Invalidate(index);
    }
    data_->instances_[index] = instance;
}

/**
 * @brief Replace one slot's affine transform without changing its tint.
 * @param index Capacity index of the placement to edit.
 * @param matrix Replacement local column-major matrix.
 */
void InstancedMesh::SetMatrixAt(std::size_t index, const std::array<float, 16>& matrix) {
    auto candidate    = data_->instances_.at(index);
    candidate.matrix_ = matrix;
    SetInstance(index, candidate);
}

/**
 * @brief Validate and publish a contiguous transform edit with one bounds invalidation per leaf.
 * @param matrices Source matrices borrowed until the call returns.
 * @param first First allocated slot to edit, including inactive slots.
 */
void InstancedMesh::SetMatrices(
    std::span<const std::array<float, 16>> matrices,
    std::size_t                            first) {
    const auto capacity = Capacity();
    if (first > capacity || matrices.size() > capacity - first) {
        throw std::out_of_range("Instance matrix range exceeds the allocated slots");
    }
    if (matrices.empty()) {
        return;
    }
    // Validate every input before detaching or changing the shared scene data.
    for (const auto& matrix : matrices) {
        InstanceData::ValidateMatrix(matrix);
    }
    if (data_.use_count() != 1) {
        data_ = std::make_shared<InstanceData>(*data_);
    }
    for (std::size_t index = 0; index < matrices.size(); ++index) {
        data_->instances_[first + index].matrix_ = matrices[index];
    }
    if (data_->bounds_) {
        data_->bounds_->Invalidate(first, matrices.size());
    }
}

/**
 * @brief Publish local positions and retain the original affine bases.
 * @param translations Contiguous XYZ positions in mesh-local space.
 * @param first Starting capacity slot, including inactive slots.
 */
void InstancedMesh::SetTranslations(std::span<const Vec3> translations, std::size_t first) {
    const auto capacity = Capacity();
    if (first > capacity || translations.size() > capacity - first) {
        throw std::out_of_range("Instance translation range exceeds the allocated slots");
    }
    if (translations.empty()) {
        return;
    }
    // Check the whole edit before detaching or touching the original transforms.
    for (const auto& position : translations) {
        if (!std::isfinite(position.x_) || !std::isfinite(position.y_) ||
            !std::isfinite(position.z_)) {
            throw std::invalid_argument("Mesh instance requires a finite translation");
        }
    }
    if (data_.use_count() != 1) {
        data_ = std::make_shared<InstanceData>(*data_);
    }
    Detail::InstanceBoundsIndex::WriteTranslations(
        data_->instances_, first, translations, data_->bounds_.get());
}

/**
 * @brief Copy the local matrix of an allocated instance.
 * @param index Capacity index of the requested placement.
 * @return Column-major matrix in mesh-local space.
 */
std::array<float, 16> InstancedMesh::GetMatrixAt(std::size_t index) const {
    return data_->instances_.at(index).matrix_;
}

/**
 * @brief Replace the RGB tint without changing the slot's matrix or opacity.
 * @param index Capacity index of the placement to edit.
 * @param color Linear red, green and blue multipliers.
 */
void InstancedMesh::SetColorAt(std::size_t index, Vec3 color) {
    auto candidate   = data_->instances_.at(index);
    candidate.color_ = color;
    SetInstance(index, candidate);
}

/**
 * @brief Return the color factor applied by a single placement.
 * @param index Capacity index of the requested placement.
 * @return Linear red, green and blue multipliers.
 */
Vec3 InstancedMesh::GetColorAt(std::size_t index) const {
    return data_->instances_.at(index).color_;
}

/**
 * @brief Validate and replace one placement's independent morph weights.
 * @param index Capacity index to update.
 * @param weights One finite coefficient per geometry target.
 */
void InstancedMesh::SetMorphAt(std::size_t index, std::span<const float> weights) {
    if (index >= Capacity()) {
        throw std::out_of_range("Morph instance index exceeds the allocated slots");
    }
    if (const auto existing = morph_overrides_.find(index); existing != morph_overrides_.end()) {
        existing->second.Set(weights);
    } else {
        // Validate before publishing the override so failed edits keep inherited weights.
        MorphWeights replacement(GetGeometry()->MorphTargets().size());
        replacement.Set(weights);
        morph_overrides_.emplace(index, std::move(replacement));
    }
}

/**
 * @brief Copy a mesh's resolved pose without retaining a link to its animator.
 * @param index Capacity index to update.
 * @param source Mesh whose target order agrees with this geometry.
 */
void InstancedMesh::SetMorphAt(std::size_t index, const Mesh& source) {
    const auto& weights = source.GetMorphWeights();
    SetMorphAt(index, weights ? weights->ResolvedValues() : std::span<const float>{});
}

/**
 * @brief Read a placement's explicit coefficients or fall back to the node's animation.
 * @param index Capacity index to inspect.
 * @return Borrowed coefficients in geometry target order.
 */
std::span<const float> InstancedMesh::GetMorphAt(std::size_t index) const {
    if (index >= Capacity()) {
        throw std::out_of_range("Morph instance index exceeds the allocated slots");
    }
    if (const auto existing = morph_overrides_.find(index); existing != morph_overrides_.end()) {
        return existing->second.ResolvedValues();
    }
    const auto& inherited = GetMorphWeights();
    return inherited ? inherited->ResolvedValues() : std::span<const float>{};
}

/**
 * @brief Remove the explicit slot pose and resume the owning mesh's animation.
 * @param index Capacity index to reset.
 */
void InstancedMesh::ClearMorphAt(std::size_t index) {
    if (index >= Capacity()) {
        throw std::out_of_range("Morph instance index exceeds the allocated slots");
    }
    morph_overrides_.erase(index);
}

}  // namespace XOS::Nerion
