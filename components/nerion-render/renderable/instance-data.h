/**
 * @file instance-data.h
 * @brief Share instance attributes across imported primitives without sharing future edits.
 */

#ifndef NXR_RENDER_RENDERABLE_INSTANCE_DATA_H
#define NXR_RENDER_RENDERABLE_INSTANCE_DATA_H

#include "instance-attribute.h"
#include "mesh-instance.h"

#include <memory>
#include <span>
#include <string_view>

namespace XOS::Nerion {

namespace Detail {
class InstanceBoundsIndex;
class InstanceCulling;
}

/**
 * @brief Validated instance array that can be assigned to one or more InstancedMesh objects.
 * @details The mesh detaches its instance array before an edit when other meshes share the data.
 */
class InstanceData final {
public:

    /**
     * @brief Allocate a fixed capacity filled with identity transforms and white color.
     * @param count Number of writable instance slots.
     */
    explicit InstanceData(std::size_t count);

    /**
     * @brief Take a completed instance array and its optional named attributes.
     * @param instances Local transforms and RGB multipliers in authored index order.
     * @param attributes Valid file-defined attributes in matching index order.
     * @throws std::invalid_argument For a non-affine transform or inconsistent attribute sizes.
     */
    explicit InstanceData(
        std::vector<MeshInstance>&&      instances,
        std::vector<InstanceAttribute>&& attributes = {});

    /**
     * @brief Copy the instance slots while retaining the same immutable extra attributes.
     * @param source Validated data to detach before an instance edit.
     */
    InstanceData(const InstanceData& source);

    /**
     * @brief Release the placement source and any retained transform intervals.
     */
    ~InstanceData();

    /**
     * @brief Keep the capacity stable for any existing InstancedMesh using this array.
     */
    InstanceData& operator=(const InstanceData&) = delete;

    /**
     * @brief Borrow the authored array while the owning data remains alive and unchanged.
     * @return Transform and RGB modulation of every allocated instance slot.
     */
    [[nodiscard]] std::span<const MeshInstance> Instances() const noexcept {
        return instances_;
    }

    /**
     * @brief Find an authored custom instance attribute such as glTF _ID.
     * @param name Case-sensitive semantic, including its leading underscore.
     * @return Borrowed named data or null, valid for the lifetime of this InstanceData owner.
     */
    [[nodiscard]] const InstanceAttribute* Attribute(std::string_view name) const noexcept;

private:

    friend class InstancedMesh;
    friend class BatchedMesh;
    friend class Detail::InstanceCulling;

    /**
     * @brief Validate an instance before publishing it to frame collectors.
     * @param instance Finite local matrix and RGB multiplier to check.
     * @throws std::invalid_argument If the transform is non-affine or any value is nonfinite.
     */
    static void Validate(const MeshInstance& instance);

    /**
     * @brief Reject a nonfinite or projective placement before updating the instance array.
     * @param matrix Candidate local-to-mesh matrix in column-major order.
     * @throws std::invalid_argument If the matrix is unsuitable for affine instance culling.
     */
    static void ValidateMatrix(const std::array<float, 16>& matrix);

    /**
     * @brief Fixed-capacity contiguous array shared until a mesh edits one instance.
     */
    std::vector<MeshInstance> instances_;

    /**
     * @brief Optional immutable imported semantics, retained without copying during edits.
     */
    std::shared_ptr<const std::vector<InstanceAttribute>> attributes_;

    /**
     * @brief Geometry-independent transform hierarchy for sources larger than one leaf.
     */
    std::unique_ptr<Detail::InstanceBoundsIndex> bounds_;
};

}  // namespace XOS::Nerion
#endif
