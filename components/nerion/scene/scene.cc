/**
 * @file scene.cc
 * @brief Implements scene hierarchy edits and the initial mesh and texture types.
 */

#include "mesh.h"
#include "../core/matrix.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <functional>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Bound an immutable position stream once for all placements of the geometry.
 * @param positions Nonempty vertex or delta stream.
 * @param project Selects the local position from each record.
 * @return Finite conservative extent, or empty if a position cannot be bounded.
 */
std::optional<GeometryBounds> ComputeBounds(const auto& positions, auto project) noexcept {
    // A single pass over immutable positions also detects streams that cannot be culled.
    auto low  = std::invoke(project, positions.front());
    auto high = low;
    for (const auto& item : positions) {
        const auto& point = std::invoke(project, item);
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
 * @brief Bound the shader's base position plus its weighted triangle position deltas.
 * @param weights Resolved coefficients in target order, or empty for the neutral shape.
 * @return Finite enclosing box, or empty if deformation may produce an unbounded position.
 */
std::optional<GeometryBounds> Geometry::TriangleBoundsForMorph(
    std::span<const float> weights) const noexcept {
    // Only triangles use this bound. Stroke and point coverage have additional screen extent.
    if (topology_ != PrimitiveTopology::TRIANGLES || !bounds_) {
        return std::nullopt;
    }
    if (weights.empty()) {
        return bounds_;
    }
    if (weights.size() != morph_targets_.size()) {
        return std::nullopt;
    }

    // Double accumulators enclose signed linear blends even when target weights cancel.
    glm::dvec3 low{bounds_->minimum_.x_, bounds_->minimum_.y_, bounds_->minimum_.z_};
    glm::dvec3 high{bounds_->maximum_.x_, bounds_->maximum_.y_, bounds_->maximum_.z_};
    auto       magnitude = glm::max(glm::abs(low), glm::abs(high));
    unsigned   terms     = 0;
    for (std::size_t index = 0; index < weights.size(); ++index) {
        const double weight = weights[index];
        // A nonfinite coefficient can reach a vector shader entry even without a position stream.
        if (!std::isfinite(weight)) {
            return std::nullopt;
        }
        if (weight == 0 || morph_targets_[index].positions_.empty()) {
            continue;
        }
        const auto& delta = morph_position_bounds_[index];
        // Retain the draw when a driver may flush the coefficient itself before multiplication.
        if (!delta || std::abs(weight) < std::numeric_limits<float>::min()) {
            return std::nullopt;
        }
        const auto& a = delta->minimum_;
        const auto& b = delta->maximum_;
        // Extrapolated negative weights reverse which end supplies the lower bound.
        const auto first = glm::dvec3{a.x_, a.y_, a.z_} * weight;
        const auto last  = glm::dvec3{b.x_, b.y_, b.z_} * weight;
        low       += glm::min(first, last);
        high      += glm::max(first, last);
        magnitude += glm::max(glm::abs(first), glm::abs(last));
        ++terms;
    }
    if (terms == 0) {
        return bounds_;
    }
    // Cover separate or fused float operations and subnormal flush, including the final cast.
    constexpr double kFloatEpsilon = std::numeric_limits<float>::epsilon();
    constexpr double kNormalMin    = std::numeric_limits<float>::min();
    const auto       error         = (2.0 * terms + 2) * (kFloatEpsilon * magnitude + kNormalMin);
    if (glm::any(glm::greaterThanEqual(magnitude + error,
                                      glm::dvec3{std::numeric_limits<float>::max()}))) {
        return std::nullopt;
    }
    low  -= error;
    high += error;
    const auto center = (low + high) * 0.5;
    return GeometryBounds{{float(low.x), float(low.y), float(low.z)},
                          {float(high.x), float(high.y), float(high.z)},
                          {float(center.x), float(center.y), float(center.z)}};
}

/**
 * @brief Publish its next draw range without rebuilding the geometry allocation.
 * @param first Source offset, clamped against the end of the geometry.
 * @param count Elements to retain beginning at first.
 */
void Geometry::SetDrawRange(std::uint32_t first, std::uint32_t count) const noexcept {
    const auto total = DrawElementCount();
    first = std::min(first, total);
    count = std::min(count, total - first);
    draw_range_.Store({first, count});
}

/**
 * @brief Recover the selected interval for this frame recording.
 * @return Range within the lifetime bounds of this geometry.
 */
DrawRange Geometry::GetDrawRange() const noexcept {
    auto range = draw_range_.Load();
    if (range.count_ == DrawRange::all_) {
        range.count_ = DrawElementCount();
    }
    return range;
}

/**
 * @brief Append the authored material interval without modifying geometry buffers.
 * @param first Source element at which the group starts.
 * @param count Number of elements in the group.
 * @param materialIndex Material array slot addressed by this interval.
 */
void Geometry::AddGroup(
    std::uint32_t first, std::uint32_t count, std::uint32_t materialIndex) const {
    groups_.push_back({{first, count}, materialIndex});
}

/**
 * @brief Count the elements that are addressable through the public range API.
 * @return Source size in the common signed native draw-count domain.
 */
std::uint32_t Geometry::DrawElementCount() const noexcept {
    auto count = vertices_.size();
    if (!indices_.empty()) {
        count = indices_.size() - unsigned(topology_ == PrimitiveTopology::LINE_LOOP);
    } else if (topology_ == PrimitiveTopology::POINTS) {
        count = points_.size();
    } else if (topology_ == PrimitiveTopology::WIDE_LINES) {
        count = wide_segments_.size();
    } else if (topology_ == PrimitiveTopology::GAUSSIAN_SPLATS) {
        count = gaussians_.size();
    }
    return static_cast<std::uint32_t>(
        std::min(count, std::size_t{std::numeric_limits<std::int32_t>::max()}));
}

/**
 * @brief Validate that the transferred vertex list contains complete triangles.
 * @param triangles Triangle indices or triangle count used to construct the mesh.
 */
Geometry::Geometry(std::vector<Vertex>&& triangles) : vertices_(std::move(triangles)) {
    if (vertices_.empty() || vertices_.size() % 3 != 0) {
        throw std::invalid_argument("Geometry requires complete triangles");
    }
    bounds_ = ComputeBounds(vertices_, &Vertex::position_);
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
    bounds_ = ComputeBounds(vertices_, &Vertex::position_);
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
 * @param morphTargets Relative or absolute attributes in the model's target order.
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
 * @param morphTargets Relative or absolute attributes in target order.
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
    bool hasColorMorph = false;
    for (auto& target : morph_targets_) {
        if (!matches(target.positions_) || !matches(target.normals_) ||
            !matches(target.tangents_) ||
            (!target.colors_.empty() && target.colors_.size() != vertices_.size())) {
            throw std::invalid_argument(
                "Morph position, normal, tangent and color streams must match the vertex count");
        }
        NormalizeAbsoluteMorph(target);
        if (!line && !target.positions_.empty()) {
            // Backends may flush subnormal deltas before multiplication. Include both outcomes.
            const auto flushable = [](float component) {
                return std::abs(component) < std::numeric_limits<float>::min();
            };
            auto delta = ComputeBounds(target.positions_, std::identity{});
            if (delta) {
                const auto& a = delta->minimum_;
                const auto& b = delta->maximum_;
                delta->minimum_.Set(flushable(a.x_) ? std::min(a.x_, 0.0f) : a.x_,
                                    flushable(a.y_) ? std::min(a.y_, 0.0f) : a.y_,
                                    flushable(a.z_) ? std::min(a.z_, 0.0f) : a.z_);
                delta->maximum_.Set(flushable(b.x_) ? std::max(b.x_, 0.0f) : b.x_,
                                    flushable(b.y_) ? std::max(b.y_, 0.0f) : b.y_,
                                    flushable(b.z_) ? std::max(b.z_, 0.0f) : b.z_);
            }
            if (morph_position_bounds_.empty()) {
                morph_position_bounds_.resize(morph_targets_.size());
            }
            const auto index = static_cast<std::size_t>(&target - morph_targets_.data());
            morph_position_bounds_[index] = delta;
        }
        if (std::ranges::any_of(target.colors_, [](const Color& color) {
                return !std::isfinite(color.r_) || !std::isfinite(color.g_) ||
                       !std::isfinite(color.b_) || !std::isfinite(color.a_);
            })) {
            throw std::invalid_argument("Vertex morph color deltas must be finite");
        }
        hasColorMorph |= !target.colors_.empty();
    }
    if (hasColorMorph && colors_.empty()) {
        // Bind the same vertex-color input for a color target with the implicit white base.
        colors_.assign(vertices_.size(), Color{1, 1, 1, 1});
    }
    if (!line) {
        bounds_ = ComputeBounds(vertices_, &Vertex::position_);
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
 * @brief Count the remaining base RGB contribution for absolute color blending.
 * @param weights Active coefficients in geometry target order.
 * @return Total authored absolute color weight.
 */
double Geometry::SumAbsoluteMorphColorWeights(std::span<const float> weights) const noexcept {
    double sum = 0;
    if (absolute_morph_colors_.any()) {
        for (std::size_t index = 0; index < weights.size(); ++index) {
            if (absolute_morph_colors_[index]) {
                sum += weights[index];
            }
        }
    }
    return sum;
}

/**
 * @brief Express absolute targets as target minus base before creating backend buffers.
 * @param target Mutable target whose provided streams follow the geometry's vertex order.
 * @throws std::invalid_argument If an absolute vector produces a nonfinite delta.
 */
void Geometry::NormalizeAbsoluteMorph(MorphTarget& target) {
    if (target.relative_) {
        return;
    }
    absolute_morph_colors_[static_cast<std::size_t>(&target - morph_targets_.data())] =
        !target.colors_.empty();
    const bool pointCloud = !points_.empty();
    // A linear blend of deltas retains the base weight 1 - sum(weights) for each attribute.
    const auto subtract = [](std::vector<Vec3>& values, const auto& baseAt) {
        for (std::size_t index = 0; index < values.size(); ++index) {
            const Vec3 base   = baseAt(index);
            auto&      value  = values[index];
            value = {value.x_ - base.x_, value.y_ - base.y_, value.z_ - base.z_};
            if (!std::isfinite(value.x_) || !std::isfinite(value.y_) || !std::isfinite(value.z_)) {
                throw std::invalid_argument("Absolute morph vectors must produce finite deltas");
            }
        }
    };
    subtract(target.positions_, [&](std::size_t index) {
        return pointCloud ? points_[index].position_ : vertices_[index].position_;
    });
    subtract(target.normals_, [&](std::size_t index) { return vertices_[index].normal_; });
    subtract(target.tangents_, [&](std::size_t index) { return vertices_[index].tangent_; });
    for (std::size_t index = 0; index < target.colors_.size(); ++index) {
        const Color base = pointCloud ? points_[index].color_
                                     : (colors_.empty() ? Color{1, 1, 1, 1} : colors_[index]);
        auto& value = target.colors_[index];
        value = {value.r_ - base.r_, value.g_ - base.g_, value.b_ - base.b_, value.a_ - base.a_};
    }
    target.relative_ = true;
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
    // Keep the existing vertex order and expose Three.js slots in +X, -X, +Y, -Y, +Z, -Z order.
    const auto box = std::make_shared<const Geometry>(std::move(vertices));
    constexpr std::array<std::uint32_t, 6> faceBySlot{3, 2, 4, 5, 0, 1};
    box->groups_.reserve(faceBySlot.size());
    for (std::uint32_t slot = 0; slot < faceBySlot.size(); ++slot) {
        box->AddGroup(faceBySlot[slot] * indices.size(), indices.size(), slot);
    }
    return box;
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
