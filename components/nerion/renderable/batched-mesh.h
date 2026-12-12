/**
 * @file batched-mesh.h
 * @brief Group heterogeneous triangle geometry behind one scene node and one material.
 */

#ifndef NXR_RENDERABLE_BATCHED_MESH_H
#define NXR_RENDERABLE_BATCHED_MESH_H

#include "instanced-mesh.h"

#include <limits>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Add geometry once, then place, tint or hide its instances by ID.
 * @details IDs remain stable when another instance moves or disappears. Deleted
 * IDs can be reused. As with Mesh, finish edits before rendering or ray queries.
 * @code
 * auto batch = std::make_shared<BatchedMesh>(1000, material);
 * auto id = batch->AddInstance(batch->AddGeometry(box));
 * batch->SetColorAt(id, {1, 0, 0});
 * scene.Add(batch);
 * @endcode
 */
class BatchedMesh final : public Object3D {
public:

    /**
     * @brief Limit the number of live instances. Geometry storage grows on demand.
     */
    explicit BatchedMesh(std::size_t maxInstances, const MeshMaterial& material = {});

    /**
     * @brief Also bound the total vertex and index reservations of all registered shapes.
     */
    BatchedMesh(
        std::size_t         maxInstances,
        std::size_t         maxVertices,
        std::size_t         maxIndices,
        const MeshMaterial& material = {});

    /**
     * @brief Release private draw groups and their shared geometry references.
     */
    ~BatchedMesh() override;

    /**
     * @brief Register a triangle mesh. Zero reservations use the current geometry sizes.
     * @return Geometry ID for AddInstance or SetGeometryAt.
     */
    std::size_t AddGeometry(
        const std::shared_ptr<const Geometry>& geometry,
        std::size_t                            reservedVertices = 0,
        std::size_t                            reservedIndices  = 0);

    /**
     * @brief Replace all placements of this shape within its original reservation.
     */
    void SetGeometryAt(std::size_t geometryId, const std::shared_ptr<const Geometry>& geometry);

    /**
     * @brief Release a shape and all of its placements, including hidden ones.
     */
    void DeleteGeometry(std::size_t geometryId);

    /**
     * @brief Create a visible, white instance at the local origin.
     * @throws std::length_error When all instance IDs are in use.
     */
    std::size_t AddInstance(std::size_t geometryId);

    /**
     * @brief Remove one placement and return its ID to the free list.
     */
    void DeleteInstance(std::size_t id);

    /**
     * @brief Switch shape without losing transform, visibility, color or picking identity.
     */
    void SetGeometryIdAt(std::size_t id, std::size_t geometryId);

    /**
     * @brief Return the registered shape of a live placement.
     */
    [[nodiscard]] std::size_t GetGeometryIdAt(std::size_t id) const;

    /**
     * @brief Set an affine column-major placement relative to this node.
     */
    void SetMatrixAt(std::size_t id, const std::array<float, 16>& matrix);

    /**
     * @brief Read the placement even while hidden.
     */
    [[nodiscard]] std::array<float, 16> GetMatrixAt(std::size_t id) const;

    /**
     * @brief Set a linear RGB multiplier, including values above one.
     */
    void SetColorAt(std::size_t id, Vec3 color);

    /**
     * @brief Read the placement's current RGB multiplier.
     */
    [[nodiscard]] Vec3 GetColorAt(std::size_t id) const;

    /**
     * @brief Exclude hidden placements from all passes, bounds and ray queries.
     */
    void SetVisibleAt(std::size_t id, bool visible);

    /**
     * @brief Test local visibility independently of the parent scene tree.
     */
    [[nodiscard]] bool GetVisibleAt(std::size_t id) const;

    /**
     * @brief Number of live placements, including hidden ones.
     */
    [[nodiscard]] std::size_t InstanceCount() const noexcept {
        return count_;
    }

    /**
     * @brief Highest supported live count, including hidden placements.
     */
    [[nodiscard]] std::size_t MaxInstanceCount() const noexcept {
        return limit_;
    }

    /**
     * @brief Unreserved vertex count available to AddGeometry.
     */
    [[nodiscard]] std::size_t UnusedVertexCount() const noexcept {
        return vertices_;
    }

    /**
     * @brief Unreserved index count available to AddGeometry.
     */
    [[nodiscard]] std::size_t UnusedIndexCount() const noexcept {
        return indices_;
    }

    /**
     * @brief Resize the instance ID range without renumbering live placements.
     * @throws std::length_error If a live ID falls outside the new range.
     */
    void SetInstanceCount(std::size_t maxInstances);

    /**
     * @brief Change the shared geometry budgets without reallocating mesh buffers.
     * @throws std::length_error If the new budgets exclude registered shapes.
     */
    void SetGeometrySize(std::size_t maxVertices, std::size_t maxIndices);

    /**
     * @brief Reclaim surplus placement buffers after a large edit, preserving live IDs.
     */
    void Optimize();

    /**
     * @brief Access the material shared by all geometry groups.
     */
    [[nodiscard]] MeshMaterial& GetMaterial() noexcept {
        return *material_;
    }

    /**
     * @brief Inspect the shared surface without changing its version.
     */
    [[nodiscard]] const MeshMaterial& GetMaterial() const noexcept {
        return *material_;
    }

    /**
     * @brief Share a non-null material with other nodes.
     */
    void SetMaterial(const std::shared_ptr<MeshMaterial>& material);

    /**
     * @brief Visit dense visible geometry groups without copying the placement buffers.
     * @details The callback borrows an InstancedMesh and its draw-slot to ID mapping.
     * Both references expire on the next edit. Do not mutate this batch during traversal.
     */
    template <class Visitor>
    void ForEachGroup(Visitor&& visit) const {
        for (const auto& group : groups_) {
            /*
             * Deleting a shape leaves a reusable slot. A hidden group has no GPU work.
             */
            if (group && !group->ids_.empty()) {
                visit(std::as_const(*group->mesh_),
                      std::span<const std::size_t>{group->ids_});
            }
        }
    }

private:

    /**
     * @brief Dense bindings for one registered shape. Allocate placements geometrically.
     */
    struct Group {
        /**
         * @brief Existing native instancing path, shared by all graphics backends.
         */
        std::unique_ptr<InstancedMesh> mesh_;

        /**
         * @brief Public ID for each visible slot.
         */
        std::vector<std::size_t> ids_;

        /**
         * @brief Vertex budget retained across geometry replacements.
         */
        std::size_t vertices_{};

        /**
         * @brief Index budget retained across geometry replacements.
         */
        std::size_t indices_{};
    };

    /**
     * @brief Mark a hidden slot, absent geometry or the end of the free list.
     */
    static constexpr auto absent_ = std::numeric_limits<std::size_t>::max();

    /**
     * @brief Reject a stale shape ID before editing storage.
     */
    [[nodiscard]] Group& Shape(std::size_t geometryId);

    /**
     * @brief Reject a deleted or out-of-range instance ID.
     */
    void Check(std::size_t id) const;

    /**
     * @brief Rebuild one dense range only when capacity changes.
     */
    void Resize(Group& group, std::size_t capacity);

    /**
     * @brief Append the stored placement, growing only this shape's dense range.
     */
    void Show(std::size_t id, Group& group);

    /**
     * @brief Compact a visible slot and repair the moved placement's reverse lookup.
     */
    void Hide(std::size_t slot, Group& group);

    /**
     * @brief Shared material retained even before the first AddGeometry.
     */
    std::shared_ptr<MeshMaterial> material_;

    /**
     * @brief Shape IDs index this sparse collection.
     */
    std::vector<std::unique_ptr<Group>> groups_;

    /**
     * @brief Each live ID addresses a shape and a dense slot. Free IDs link through second.
     */
    std::vector<std::pair<std::size_t, std::size_t>> locations_;

    /**
     * @brief Authored values persist across visibility and geometry changes.
     */
    std::vector<MeshInstance> placements_;

    /**
     * @brief First reusable instance ID.
     */
    std::size_t free_{absent_};

    /**
     * @brief Lowest free geometry ID, or absent when the shape array is dense.
     */
    std::size_t first_hole_{absent_};

    /**
     * @brief Current number of assigned IDs.
     */
    std::size_t count_{};

    /**
     * @brief Maximum number of live instances across all shapes.
     */
    std::size_t limit_;

    /**
     * @brief Remaining vertex reservation.
     */
    std::size_t vertices_;

    /**
     * @brief Remaining index reservation.
     */
    std::size_t indices_;
};

}  // namespace XOS::Nerion
#endif
