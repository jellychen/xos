/**
 * @file batched-mesh.cc
 * @brief Maintain stable placement IDs while recording only dense visible instances.
 */

#include "batched-mesh.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Default to unbounded geometry reservations without allocating either budget.
 */
BatchedMesh::BatchedMesh(std::size_t maxInstances, const MeshMaterial& material)
    : BatchedMesh(maxInstances, absent_, absent_, material) {
}

/**
 * @brief Allocate only the shared material until geometry or placements arrive.
 */
BatchedMesh::BatchedMesh(
    std::size_t         maxInstances,
    std::size_t         maxVertices,
    std::size_t         maxIndices,
    const MeshMaterial& material)
    : material_(std::make_shared<MeshMaterial>(material)),
      limit_(maxInstances),
      vertices_(maxVertices),
      indices_(maxIndices) {
}

/**
 * @brief Release dense groups before the last material reference.
 */
BatchedMesh::~BatchedMesh() = default;

/**
 * @brief Verify the geometry ID still identifies a registered shape.
 */
BatchedMesh::Group& BatchedMesh::Shape(std::size_t geometryId) {
    if (geometryId >= groups_.size() || !groups_[geometryId]) {
        throw std::out_of_range("Unknown batch geometry");
    }
    return *groups_[geometryId];
}

/**
 * @brief Keep recycled IDs inaccessible until a new placement claims them.
 */
void BatchedMesh::Check(std::size_t id) const {
    if (id >= locations_.size() || locations_[id].first == absent_) {
        throw std::out_of_range("Unknown batch instance");
    }
}

/**
 * @brief Register a shape without reserving maxInstances slots for every geometry.
 */
std::size_t BatchedMesh::AddGeometry(
    const std::shared_ptr<const Geometry>& geometry,
    std::size_t                            reservedVertices,
    std::size_t                            reservedIndices) {
    if (!geometry) {
        throw std::invalid_argument("Batch requires triangle geometry");
    }
    const auto vertices = reservedVertices ? reservedVertices : geometry->Vertices().size();
    const auto indices  = reservedIndices ? reservedIndices : geometry->Indices().size();
    if (vertices < geometry->Vertices().size() || indices < geometry->Indices().size() ||
        vertices > vertices_ || indices > indices_) {
        throw std::length_error("Geometry exceeds batch reservation");
    }
    auto shape       = std::make_unique<Group>();
    shape->vertices_ = vertices;
    shape->indices_  = indices;
    shape->mesh_     = std::make_unique<InstancedMesh>(geometry, MeshMaterial{}, 0);
    shape->mesh_->SetMaterial(material_);
    /*
     * Commit the budgets only after all potentially throwing allocations complete.
     */
    const auto id = first_hole_ == absent_ ? groups_.size() : first_hole_;
    if (id == groups_.size()) {
        groups_.push_back(std::move(shape));
    } else {
        groups_[id] = std::move(shape);
        first_hole_ = absent_;
        for (auto next = id + 1; next < groups_.size(); ++next) {
            if (!groups_[next]) {
                first_hole_ = next;
                break;
            }
        }
    }
    vertices_ -= vertices;
    indices_ -= indices;
    return id;
}

/**
 * @brief Preserve all IDs and instance buffers when replacing the source geometry.
 */
void BatchedMesh::SetGeometryAt(
    std::size_t                            geometryId,
    const std::shared_ptr<const Geometry>& geometry) {
    auto& shape = Shape(geometryId);
    if (!geometry || geometry->Topology() != PrimitiveTopology::TRIANGLES ||
        !geometry->PointVertices().empty() || !geometry->WideLineSegments().empty() ||
        geometry->Vertices().size() > shape.vertices_ ||
        geometry->Indices().size() > shape.indices_) {
        throw std::invalid_argument("Replacement does not fit the batch geometry");
    }
    shape.mesh_->SetGeometry(geometry);
}

/**
 * @brief Retire hidden and visible placements before releasing the group.
 */
void BatchedMesh::DeleteGeometry(std::size_t geometryId) {
    auto& shape = Shape(geometryId);
    for (std::size_t id = 0; id < locations_.size(); ++id) {
        if (locations_[id].first == geometryId) {
            /*
             * The entire draw group is about to disappear. Return its IDs directly
             * without compacting the discarded buffer or detaching a retained copy.
             */
            locations_[id] = {absent_, free_};
            free_          = id;
            --count_;
        }
    }
    vertices_ += shape.vertices_;
    indices_ += shape.indices_;
    groups_[geometryId].reset();
    first_hole_ = std::min(first_hole_, geometryId);
}

/**
 * @brief Validate the entire shrink before unlinking any free IDs.
 */
void BatchedMesh::SetInstanceCount(std::size_t maxInstances) {
    if (maxInstances < locations_.size()) {
        for (auto id = maxInstances; id < locations_.size(); ++id) {
            if (locations_[id].first != absent_) {
                throw std::length_error("Batch resize would discard live placements");
            }
        }
        locations_.resize(maxInstances);
        placements_.resize(maxInstances);
        /*
         * Rebuild the chain because deleted tail entries may occur anywhere in it.
         */
        free_ = absent_;
        for (auto end = maxInstances; end > 0; --end) {
            if (locations_[end - 1].first == absent_) {
                locations_[end - 1].second = free_;
                free_                      = end - 1;
            }
        }
    }
    limit_ = maxInstances;
}

/**
 * @brief Subtract each reservation independently to avoid overflowing the combined size.
 */
void BatchedMesh::SetGeometrySize(std::size_t maxVertices, std::size_t maxIndices) {
    for (const auto& shape : groups_) {
        if (!shape) {
            continue;
        }
        if (shape->vertices_ > maxVertices || shape->indices_ > maxIndices) {
            throw std::length_error("Batch resize would discard registered geometry");
        }
        maxVertices -= shape->vertices_;
        maxIndices -= shape->indices_;
    }
    vertices_ = maxVertices;
    indices_  = maxIndices;
}

/**
 * @brief Build replacement placement storage before swapping out the live instance range.
 */
void BatchedMesh::Resize(Group& group, std::size_t capacity) {
    /*
     * Visible slots are already validated and contiguous. A fresh bounds index
     * is initially dirty, so no per-slot validation or invalidation is necessary.
     * Preserve the mesh, its geometry and material across capacity changes.
     */
    auto data = std::make_shared<InstanceData>(capacity);
    std::ranges::copy(group.mesh_->Instances(), data->instances_.begin());
    group.ids_.reserve(capacity);
    group.mesh_->data_ = std::move(data);
}

/**
 * @brief Trim high-water marks explicitly, keeping ordinary frame traversal allocation-free.
 */
void BatchedMesh::Optimize() {
    for (auto& group : groups_) {
        if (group && group->ids_.size() < group->mesh_->Capacity()) {
            Resize(*group, group->ids_.size());
            group->ids_.shrink_to_fit();
        }
    }
    auto end = locations_.size();
    while (end && locations_[end - 1].first == absent_) {
        --end;
    }
    const auto limit = limit_;
    SetInstanceCount(end);
    limit_ = limit;
    locations_.shrink_to_fit();
    placements_.shrink_to_fit();
}

/**
 * @brief Grow a full placement range geometrically and publish the new slot last.
 */
void BatchedMesh::Show(std::size_t id, Group& group) {
    const auto slot = group.ids_.size();
    if (slot == group.mesh_->Capacity()) {
        const auto capacity = slot + std::min(limit_ - slot, std::max<std::size_t>(slot, 1));
        Resize(group, capacity);
    }
    group.mesh_->SetInstance(slot, placements_[id]);
    group.ids_.push_back(id);
    group.mesh_->SetCount(slot + 1);
    locations_[id].second = slot;
}

/**
 * @brief Fill the gap with the last visible slot. No vector erase or GPU readback is needed.
 */
void BatchedMesh::Hide(std::size_t slot, Group& group) {
    const auto last = group.ids_.back();
    if (slot + 1 != group.ids_.size()) {
        group.mesh_->SetInstance(slot, placements_[last]);
        group.ids_[slot]        = last;
        locations_[last].second = slot;
    }
    group.ids_.pop_back();
    group.mesh_->SetCount(group.ids_.size());
}

/**
 * @brief Reserve an ID before growing the group and roll back on allocation failure.
 */
std::size_t BatchedMesh::AddInstance(std::size_t geometryId) {
    auto& shape = Shape(geometryId);
    if (count_ == limit_) {
        throw std::length_error("Batch instance limit reached");
    }
    if (free_ == absent_) {
        /*
         * Grow the reverse map first so both arrays can publish a new ID atomically.
         */
        if (locations_.size() == locations_.capacity()) {
            locations_.reserve(
                count_ + std::min(limit_ - count_, std::max<std::size_t>(count_, 1)));
        }
        placements_.emplace_back();
        locations_.emplace_back(absent_, absent_);
        free_ = locations_.size() - 1;
    }
    const auto id   = free_;
    const auto next = locations_[id].second;
    placements_[id] = {};
    Show(id, shape);
    locations_[id].first = geometryId;
    free_                = next;
    ++count_;
    return id;
}

/**
 * @brief Return the slot to the intrusive free list without allocating on deletion.
 */
void BatchedMesh::DeleteInstance(std::size_t id) {
    SetVisibleAt(id, false);
    locations_[id] = {absent_, free_};
    free_          = id;
    --count_;
}

/**
 * @brief Allocate the destination first so a failed move leaves the source visible.
 */
void BatchedMesh::SetGeometryIdAt(std::size_t id, std::size_t geometryId) {
    Check(id);
    auto& destination      = Shape(geometryId);
    const auto [old, slot] = locations_[id];
    if (old != geometryId && slot != absent_) {
        Show(id, destination);
        Hide(slot, Shape(old));
    }
    locations_[id].first = geometryId;
}

/**
 * @brief Resolve an instance independently of its current draw order.
 */
std::size_t BatchedMesh::GetGeometryIdAt(std::size_t id) const {
    Check(id);
    return locations_[id].first;
}

/**
 * @brief Update the dense placement or validate a hidden transform before retaining it.
 */
void BatchedMesh::SetMatrixAt(std::size_t id, const std::array<float, 16>& matrix) {
    Check(id);
    const auto [geometry, slot] = locations_[id];
    if (slot != absent_) {
        Shape(geometry).mesh_->SetMatrixAt(slot, matrix);
    } else {
        InstanceData::ValidateMatrix(matrix);
    }
    placements_[id].matrix_ = matrix;
}

/**
 * @brief Return the local transform without exposing mutable buffer storage.
 */
std::array<float, 16> BatchedMesh::GetMatrixAt(std::size_t id) const {
    Check(id);
    return placements_[id].matrix_;
}

/**
 * @brief Retain valid color edits even if the instance has no current GPU slot.
 */
void BatchedMesh::SetColorAt(std::size_t id, Vec3 color) {
    Check(id);
    const auto [geometry, slot] = locations_[id];
    if (slot != absent_) {
        Shape(geometry).mesh_->SetColorAt(slot, color);
    } else {
        InstanceData::Validate({placements_[id].matrix_, color});
    }
    placements_[id].color_ = color;
}

/**
 * @brief Read the authored linear tint.
 */
Vec3 BatchedMesh::GetColorAt(std::size_t id) const {
    Check(id);
    return placements_[id].color_;
}

/**
 * @brief Avoid touching placement buffers when the requested state already holds.
 */
void BatchedMesh::SetVisibleAt(std::size_t id, bool visible) {
    if (GetVisibleAt(id) == visible) {
        return;
    }
    auto& [geometry, slot] = locations_[id];
    if (visible) {
        Show(id, Shape(geometry));
    } else {
        Hide(slot, Shape(geometry));
        slot = absent_;
    }
}

/**
 * @brief Dense slot membership defines visibility for both rendering and picking.
 */
bool BatchedMesh::GetVisibleAt(std::size_t id) const {
    Check(id);
    return locations_[id].second != absent_;
}

/**
 * @brief Rebind each group to a single shared surface without changing placements.
 */
void BatchedMesh::SetMaterial(const std::shared_ptr<MeshMaterial>& material) {
    if (!material) {
        throw std::invalid_argument("Batch needs a material");
    }
    if (material_ == material) {
        return;
    }
    for (const auto& group : groups_) {
        if (group) {
            group->mesh_->SetMaterial(material);
        }
    }
    material_ = material;
}

}  // namespace XOS::Nerion
