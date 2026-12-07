/**
 * @file instanced-mesh.cc
 * @brief Construct independent mesh placement sets and publish slot edits.
 */

#include "instanced-mesh.h"

#include <stdexcept>

namespace XOS::Nerion {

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

}  // namespace XOS::Nerion
