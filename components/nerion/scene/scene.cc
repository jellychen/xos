/**
 * @file scene.cc
 * @brief Implements scene hierarchy edits and the initial mesh and texture types.
 */

#include "mesh.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Bound the positions once for all rigid instances of an immutable vertex stream.
 * @param vertices Validated nonempty triangle vertices.
 * @return Finite conservative extent, or empty if a position cannot be bounded.
 */
std::optional<GeometryBounds> ComputeBounds(std::span<const Vertex> vertices) noexcept {
    auto low  = vertices.front().position_;
    auto high = low;
    for (const auto& vertex : vertices) {
        const auto& point = vertex.position_;
        if (!std::isfinite(point.x_) || !std::isfinite(point.y_) || !std::isfinite(point.z_)) {
            return std::nullopt;
        }
        low  = {std::min(low.x_, point.x_), std::min(low.y_, point.y_), std::min(low.z_, point.z_)};
        high = {std::max(high.x_, point.x_), std::max(high.y_, point.y_), std::max(high.z_, point.z_)};
    }
    const Vec3 center{
        std::midpoint(low.x_, high.x_),
        std::midpoint(low.y_, high.y_),
        std::midpoint(low.z_, high.z_)};
    return GeometryBounds{low, high, center};
}

}  // namespace

/**
 * @brief Validate that the transferred vertex list contains complete triangles.
 * @param triangles Triangle indices or triangle count used to construct the mesh.
 */
Geometry::Geometry(std::vector<Vertex>&& triangles) : vertices_(std::move(triangles)) {
    if (vertices_.empty() || vertices_.size() % 3 != 0) {
        throw std::invalid_argument("Geometry requires complete triangles");
    }
    bounds_ = ComputeBounds(vertices_);
}

/**
 * @brief Copy a borrowed triangle list so the caller can retain its vertex array.
 * @param triangles Borrowed triangle-list vertices copied into the geometry.
 */
Geometry::Geometry(const std::vector<Vertex>& triangles) : Geometry(std::vector{triangles}) {
}

/**
 * @brief Validate triangle order and index ranges once before a geometry can enter the draw cache.
 * @param indices Triangle or draw indices referenced by the operation.
 * @param vertices Vertex data used to construct the mesh.
 */
Geometry::Geometry(std::vector<Vertex>&& vertices, std::vector<std::uint32_t>&& indices)
    : vertices_(std::move(vertices)), indices_(std::move(indices)) {
    if (indices_.empty() || indices_.size() % 3 != 0) {
        throw std::invalid_argument("Indexed geometry requires complete triangles");
    }
    if (std::ranges::any_of(indices_, [this](auto index) { return index >= vertices_.size(); })) {
        throw std::invalid_argument("Geometry index is outside its vertex array");
    }
    bounds_ = ComputeBounds(vertices_);
}

/**
 * @brief Copy borrowed indexed geometry into immutable storage.
 * @param vertices Vertex data referenced by the index or face list.
 * @param indices Indices addressing the corresponding vertex array.
 */
Geometry::Geometry(const std::vector<Vertex>& vertices, const std::vector<std::uint32_t>& indices)
    : Geometry(std::vector{vertices}, std::vector{indices}) {
}

/**
 * @brief Build triangles with one skin influence record per vertex.
 * @param vertices Geometry attributes in draw order.
 * @param indices Triangle indices, or empty for consecutive vertices.
 * @param skin Joint influences in the same order as vertices.
 */
Geometry::Geometry(
    std::vector<Vertex>&&        vertices,
    std::vector<std::uint32_t>&& indices,
    std::vector<SkinVertex>&&    skin)
    : Geometry(std::move(vertices), std::move(indices), std::move(skin), {}) {
    if (skin_.empty()) {
        throw std::invalid_argument("Skinned geometry requires joint influences");
    }
}

/**
 * @brief Build triangles with optional deformation, alternate UVs and linear colors.
 * @param vertices Geometry attributes in draw order.
 * @param indices Triangle indices, or empty for consecutive vertices.
 * @param skin Joint influences in the same order as vertices.
 * @param morphTargets Relative deformations in the model's target order.
 * @param secondaryUvs Alternate coordinates in vertex order, or empty for primary UV only.
 * @param colors Linear RGBA multipliers in vertex order, or empty for white.
 */
Geometry::Geometry(
    std::vector<Vertex>&&        vertices,
    std::vector<std::uint32_t>&& indices,
    std::vector<SkinVertex>&&    skin,
    std::vector<MorphTarget>&&   morphTargets,
    std::vector<SecondaryUv>&&   secondaryUvs,
    std::vector<Color>&&         colors)
    : Geometry(
          PrimitiveTopology::TRIANGLES,
          std::move(vertices),
          std::move(indices),
          std::move(skin),
          std::move(morphTargets),
          std::move(secondaryUvs),
          std::move(colors)) {
}

/**
 * @brief Validate vertex connectivity once so native draws share the resulting buffers.
 * @param topology Intended draw mode. Point data uses its separate compact constructor.
 * @param vertices Interleaved base attributes.
 * @param indices Optional element order referencing the vertices.
 * @param skin Optional bone influences in triangle vertex order.
 * @param morphTargets Relative attribute deltas in target order.
 * @param secondaryUvs Optional extra UV channels.
 * @param colors Optional RGBA multipliers.
 */
Geometry::Geometry(
    PrimitiveTopology            topology,
    std::vector<Vertex>&&        vertices,
    std::vector<std::uint32_t>&& indices,
    std::vector<SkinVertex>&&    skin,
    std::vector<MorphTarget>&&   morphTargets,
    std::vector<SecondaryUv>&&   secondaryUvs,
    std::vector<Color>&&         colors)
    : topology_(topology),
      vertices_(std::move(vertices)),
      indices_(std::move(indices)),
      skin_(std::move(skin)),
      morph_targets_(std::move(morphTargets)),
      secondary_uvs_(std::move(secondaryUvs)),
      colors_(std::move(colors)) {
    const auto count = indices_.empty() ? vertices_.size() : indices_.size();
    const bool line  = IsLine();
    // Native connected paths accept any length above one. Only independent groups use a divisor.
    const bool complete = line
                              ? count >= 2 && (UsesLineStrip() || count % 2 == 0)
                              : topology == PrimitiveTopology::TRIANGLES && count && count % 3 == 0;
    if (!complete || (!skin_.empty() && (line || vertices_.size() != skin_.size())) ||
        (!secondary_uvs_.empty() && secondary_uvs_.size() != vertices_.size()) ||
        (!colors_.empty() && colors_.size() != vertices_.size()) ||
        std::ranges::any_of(indices_, [this](auto index) { return index >= vertices_.size(); })) {
        throw std::invalid_argument("Invalid geometry connectivity or attribute stream");
    }
    if (morph_targets_.size() > MorphWeights::capacity_) {
        throw std::length_error("Geometry has too many morph targets");
    }
    const auto matches = [&](const std::vector<Vec3>& deltas) {
        return deltas.empty() || deltas.size() == vertices_.size();
    };
    for (const auto& target : morph_targets_) {
        if (!matches(target.positions_) || !matches(target.normals_) ||
            !matches(target.tangents_) || !target.colors_.empty()) {
            throw std::invalid_argument(
                "Vertex morphs require matching position, normal and tangent streams");
        }
    }
    if (!line) {
        bounds_ = ComputeBounds(vertices_);
    } else {
        // Use original accessor bounds for transparent sorting regardless of index order.
        auto low  = vertices_.front().position_;
        auto high = low;
        for (const auto& vertex : vertices_) {
            const auto& p = vertex.position_;
            if (!std::isfinite(p.x_) || !std::isfinite(p.y_) || !std::isfinite(p.z_)) {
                throw std::invalid_argument("Line positions must be finite");
            }
            low  = {std::min(low.x_, p.x_), std::min(low.y_, p.y_), std::min(low.z_, p.z_)};
            high = {std::max(high.x_, p.x_), std::max(high.y_, p.y_), std::max(high.z_, p.z_)};
        }
        primitive_center_ = {
            std::midpoint(low.x_, high.x_),
            std::midpoint(low.y_, high.y_),
            std::midpoint(low.z_, high.z_)};
        // Metal and Vulkan close a loop by returning to the first element in a native strip.
        const bool loop = topology == PrimitiveTopology::LINE_LOOP;
        if (count > std::size_t(std::numeric_limits<std::int32_t>::max()) - unsigned(loop)) {
            throw std::length_error("Line geometry exceeds the native index count");
        }
        if (loop) {
            if (indices_.empty()) {
                indices_.resize(count + 1);
                std::iota(indices_.begin(), indices_.end() - 1, std::uint32_t{0});
                indices_.back() = 0;
            } else {
                const auto first = indices_.front();
                indices_.push_back(first);
            }
        }
    }
}

/**
 * @brief Copy borrowed vertex, index and skin arrays into immutable storage.
 * @param vertices Vertex data referenced by the index or face list.
 * @param indices Indices addressing the corresponding vertex array.
 * @param skin Skinning attributes in vertex order.
 */
Geometry::Geometry(
    const std::vector<Vertex>&        vertices,
    const std::vector<std::uint32_t>& indices,
    const std::vector<SkinVertex>&    skin)
    : Geometry(std::vector{vertices}, std::vector{indices}, std::vector{skin}) {
}

/**
 * @brief Build an axis-aligned box with independent UVs for each face.
 * @param width Width of the affected image or rendering region.
 * @param depth Depth attachment or depth data consumed by the operation.
 * @param height Box height in local units.
 * @return Owned geometry for a box with the requested dimensions.
 */
std::shared_ptr<const Geometry> Geometry::Box(float width, float height, float depth) {
    if (!(width > 0 && height > 0 && depth > 0) || !std::isfinite(width) ||
        !std::isfinite(height) || !std::isfinite(depth)) {
        throw std::invalid_argument("Box dimensions must be finite and positive");
    }

    // Half width from the origin to the side faces.
    const float x = width / 2;
    // Half height from the origin to the top and bottom faces.
    const float y = height / 2;
    // Half depth from the origin to the front and back faces.
    const float z = depth / 2;
    // Positions reused by adjacent faces.
    const std::array<Vec3, 8> corners{
        {
         {-x, -y, -z},
         {x, -y, -z},
         {x, y, -z},
         {-x, y, -z},
         {-x, -y, z},
         {x, -y, z},
         {x, y, z},
         {-x, y, z},
         }
    };
    // Four perimeter vertices per face in consistent winding order.
    constexpr std::array<std::array<int, 4>, 6> faces{
        {
         {4, 5, 6, 7},
         {1, 0, 3, 2},
         {0, 4, 7, 3},
         {5, 1, 2, 6},
         {7, 6, 2, 3},
         {0, 1, 5, 4},
         }
    };
    // Top-to-bottom UV coordinates for one face.
    constexpr std::array<Vec2, 4> uv{
        {{0, 1}, {1, 1}, {1, 0}, {0, 0}}
    };
    // Two triangles covering each face.
    constexpr std::array<int, 6> indices{0, 1, 2, 0, 2, 3};
    // Outward unit normals in the same order as the six faces.
    constexpr std::array<Vec3, 6> normals{
        {{0, 0, 1}, {0, 0, -1}, {-1, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, -1, 0}}
    };

    // Expanded triangle list with independent face UVs.
    std::vector<Vertex> vertices;
    vertices.reserve(36);
    for (std::size_t face = 0; face < faces.size(); ++face) {
        for (int index : indices) {
            vertices.push_back({corners[faces[face][index]], uv[index], normals[face], {}, 0});
        }
    }
    return std::make_shared<const Geometry>(std::move(vertices));
}

/**
 * @brief Create an indexed rectangle in the XY plane with +Z-facing winding.
 * @param width Full extent along X in local units.
 * @param height Full extent along Y in local units.
 * @return Two counterclockwise triangles with top-down UVs.
 */
std::shared_ptr<const Geometry> Geometry::Plane(float width, float height) {
    if (!(width > 0 && height > 0) || !std::isfinite(width) || !std::isfinite(height)) {
        throw std::invalid_argument("Plane dimensions must be finite and positive");
    }
    const float x = width * 0.5f;
    const float y = height * 0.5f;
    constexpr Vec3 normal{0, 0, 1};
    return std::make_shared<const Geometry>(
        std::vector<Vertex>{
            {{-x, -y, 0}, {0, 1}, normal},
            {{ x, -y, 0}, {1, 1}, normal},
            {{ x,  y, 0}, {1, 0}, normal},
            {{-x,  y, 0}, {0, 0}, normal}},
        std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3});
}

/**
 * @brief Create a scene node with a stable process-local creation order.
 */
Object3D::Object3D() noexcept
    : id_([] {
          // Allocation threads need unique IDs. No other object state is published here.
          static std::atomic<std::uint64_t> nextId{};
          return nextId.fetch_add(1, std::memory_order_relaxed);
      }()) {
}

/**
 * @brief Invalidate child parent links before shared references to child nodes are released.
 */
Object3D::~Object3D() {
    for (const auto& child : children_) {
        child->parent_ = nullptr;
    }
}

/**
 * @brief Store a node's local factor for the next scene traversal.
 * @param opacity Finite opacity in [0, 1].
 * @throws std::invalid_argument If the value is outside the supported range.
 */
void Object3D::SetOpacity(float opacity) {
    // A finite, normalized factor keeps the accumulated value valid at every tree depth.
    if (!(opacity >= 0.0f && opacity <= 1.0f)) {
        throw std::invalid_argument("Object3D opacity must be between zero and one");
    }
    opacity_ = opacity;
}

/**
 * @brief Author a centered collider and body settings for this node.
 * @details A Scene-owned world reconciles edits before stepping or querying. With a standalone
 * world, call PhysicsWorld::SyncScene after editing properties or scene membership.
 * @param collider Shape with dimensions in world units.
 * @param options Motion, material, and collision-filter settings.
 */
void Object3D::SetPhysics(const Collider& collider, const RigidBodyOptions& options) {
    options.Validate();
    const PhysicsBodyProperties properties{collider, options};
    if (physics_) {
        if (*physics_ == properties) {
            return;
        }
        *physics_ = properties;
    } else {
        physics_ = std::make_unique<PhysicsBodyProperties>(properties);
    }
    MarkPhysicsChanged();
}

/**
 * @brief Remove the authored body. The next SyncScene detaches it from Bullet.
 */
void Object3D::ClearPhysics() noexcept {
    if (physics_) {
        physics_.reset();
        MarkPhysicsChanged();
    }
}

/**
 * @brief Invalidate the cached authored-body registration in each owning scene.
 */
void Object3D::MarkPhysicsChanged() noexcept {
    // Walk only the ancestors so unchanged rendered subtrees need no physics scan each tick.
    for (auto* node = this; node; node = node->parent_) {
        ++node->physics_revision_;
    }
}

/**
 * @brief Check ancestry, then attach transactionally by reserving ownership before removing the old
 * link.
 * @param child Process ID of the owned subprocess.
 */
void Object3D::Add(std::shared_ptr<Object3D> child) {
    if (!child) {
        throw std::invalid_argument("Cannot add an empty scene node");
    }
    // A node cannot adopt one of its ancestors because traversal and transform composition require
    // an acyclic tree.
    for (auto* ancestor = this; ancestor; ancestor = ancestor->parent_) {
        if (ancestor == child.get()) {
            throw std::invalid_argument("Adding this scene node would create a cycle");
        }
    }
    if (child->parent_ == this) {
        return;
    }
    // Acquire ownership in the new parent first. If allocation fails, the old parent still owns the
    // unchanged node.
    children_.push_back(child);
    // Detach only after the new parent's insertion succeeds, then publish the new observer link.
    if (child->parent_) {
        child->parent_->Remove(*child);
    }
    child->parent_ = this;
    if (child->physics_revision_ != 0) {
        MarkPhysicsChanged();
    }
}

/**
 * @brief Find a direct child, clear its observer link, and release the parent's ownership.
 * @param child Process ID of the owned subprocess.
 * @return True when the object was found and removed from its parent.
 */
bool Object3D::Remove(const Object3D& child) noexcept {
    // Direct child entry to erase, when present.
    const auto found = std::ranges::find(children_, &child, &std::shared_ptr<Object3D>::get);
    if (found == children_.end()) {
        return false;
    }
    if (child.physics_revision_ != 0) {
        MarkPhysicsChanged();
    }
    (*found)->parent_ = nullptr;
    OnChildRemoved(child);
    children_.erase(found);
    return true;
}

/**
 * @brief Ordinary scene nodes keep no additional child-specific metadata.
 * @param child Detached object, unused for an ordinary scene node.
 */
void Object3D::OnChildRemoved(const Object3D&) noexcept {
}

/**
 * @brief Reuse the const lookup because it does not mutate the scene.
 * @param wanted Requested value or state used for matching.
 * @return Borrowed matching object, or null if no object has that name.
 */
Object3D* Object3D::GetObjectByName(std::string_view wanted) noexcept {
    return const_cast<Object3D*>(std::as_const(*this).GetObjectByName(wanted));
}

/**
 * @brief Search depth first, respecting insertion order when names are repeated.
 * @param wanted Requested value or state used for matching.
 * @return Borrowed matching object, or null if no object has that name.
 */
const Object3D* Object3D::GetObjectByName(std::string_view wanted) const noexcept {
    if (name_ == wanted) {
        return this;
    }
    for (const auto& child : children_) {
        if (const auto* result = std::as_const(*child).GetObjectByName(wanted)) {
            return result;
        }
    }
    return nullptr;
}

/**
 * @brief Keep a valid shared geometry and copy or move this node's material.
 * @param geometry Geometry and draw data referenced by the command.
 * @param materialValue Material assigned to the new mesh.
 */
Mesh::Mesh(std::shared_ptr<const Geometry> geometry, const MeshMaterial& materialValue)
    : Mesh(std::move(geometry), MeshMaterial{materialValue}) {
}

/**
 * @brief Create a mesh by transferring a temporary material into the new node.
 * @param geometry Geometry containing the vertices and attribute streams needed by the operation.
 * @param materialValue Material transferred into the new mesh.
 */
Mesh::Mesh(std::shared_ptr<const Geometry> geometry, MeshMaterial&& materialValue)
    : material_(std::move(materialValue)), geometry_(std::move(geometry)) {
    if (!geometry_ || geometry_->Topology() != PrimitiveTopology::TRIANGLES) {
        throw std::invalid_argument("Mesh requires triangle geometry");
    }
    if (!geometry_->MorphTargets().empty()) {
        morph_weights_ = std::make_shared<MorphWeights>(geometry_->MorphTargets().size());
    }
}

/**
 * @brief Return the target index for an authoring name, or an empty result.
 * @param name Authoring name used to look up the property or target.
 * @return Zero-based index of the named target, or an empty result if absent.
 */
std::optional<std::size_t> Mesh::GetMorphTargetIndex(std::string_view name) const noexcept {
    const auto targets = geometry_->MorphTargets();
    const auto found   = std::ranges::find(targets, name, &MorphTarget::name_);
    return found == targets.end() ? std::nullopt
                                  : std::optional<std::size_t>(found - targets.begin());
}

/**
 * @brief Change one target's relative weight for this mesh instance.
 * @param target Zero-based index in this geometry's morph target list.
 * @param weight Finite relative morph influence. Negative values extrapolate.
 */
void Mesh::SetMorphWeight(std::size_t target, float weight) {
    if (!morph_weights_) {
        throw std::out_of_range("Mesh has no morph targets");
    }
    morph_weights_->Set(target, weight);
}

/**
 * @brief Share weights with another primitive with the same target count.
 * @param weights Shared weight storage with the same target count as this mesh.
 */
void Mesh::SetMorphWeights(const std::shared_ptr<MorphWeights>& weights) {
    if (!weights || weights->Values().size() != geometry_->MorphTargets().size()) {
        throw std::invalid_argument("Morph weights must match mesh geometry");
    }
    morph_weights_ = weights;
}

}  // namespace XOS::Nerion
