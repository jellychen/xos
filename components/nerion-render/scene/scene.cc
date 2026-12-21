/**
 * @file scene.cc
 * @brief Implements shared geometry and mesh state.
 */

#include "mesh.h"
#include "../core/matrix.h"

#include <algorithm>
#include <array>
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
    /*
     * An editable mesh may not have received its first vertex yet. It has no
     * culling volume until its initial attribute stream has been published.
     */
    if (positions.empty()) {
        return std::nullopt;
    }
    auto low  = std::invoke(project, positions.front());
    auto high = low;
    for (const auto& item : positions) {
        const auto& point = std::invoke(project, item);
        if (!std::isfinite(point.x_) || !std::isfinite(point.y_) || !std::isfinite(point.z_)) {
            return std::nullopt;
        }
        low  = {std::min(low.x_, point.x_), std::min(low.y_, point.y_), std::min(low.z_, point.z_)};
        high = {
            std::max(high.x_, point.x_), std::max(high.y_, point.y_), std::max(high.z_, point.z_)};
    }
    const Vec3 center{
        std::midpoint(low.x_, high.x_),
        std::midpoint(low.y_, high.y_),
        std::midpoint(low.z_, high.z_)};
    return GeometryBounds{low, high, center};
}

/**
 * @brief Bound the input positions of each joint for conservative shadow projection.
 * @param vertices Immutable geometry ordered identically to its skin stream.
 * @param skin Validated joint indices and authored blend weights.
 * @param jointCount Smallest joint palette addressed by the geometry.
 * @return Joint extents in palette order, empty if convex skinning cannot be proven.
 */
std::vector<std::optional<GeometryBounds>> BuildSkinJointBounds(
    std::span<const Vertex>     vertices,
    std::span<const SkinVertex> skin,
    unsigned                    jointCount) {
    std::vector<std::optional<GeometryBounds>> bounds(jointCount);
    for (std::size_t vertex = 0; vertex < skin.size(); ++vertex) {
        const auto& position  = vertices[vertex].position_;
        const auto& influence = skin[vertex];
        if (!std::isfinite(position.x_) || !std::isfinite(position.y_) ||
            !std::isfinite(position.z_) ||
            std::abs(
                std::accumulate(influence.weights_.begin(), influence.weights_.end(), 0.0) - 1.0) >
                SkinVertex::weight_sum_tolerance_) {
            return {};
        }
        for (unsigned lane = 0; lane < influence.weights_.size(); ++lane) {
            const float weight = influence.weights_[lane];
            if (!(weight >= 0.0f && std::isfinite(weight))) {
                // Negative or undefined weights can move a vertex outside the union of joints.
                return {};
            }
            if (weight == 0.0f) {
                continue;
            }
            auto& extent = bounds[static_cast<unsigned>(influence.joints_[lane])];
            if (!extent) {
                extent = GeometryBounds{position, position, position};
                continue;
            }
            auto& lo = extent->minimum_;
            auto& hi = extent->maximum_;
            lo.Set(
                std::min(lo.x_, position.x_),
                std::min(lo.y_, position.y_),
                std::min(lo.z_, position.z_));
            hi.Set(
                std::max(hi.x_, position.x_),
                std::max(hi.y_, position.y_),
                std::max(hi.z_, position.z_));
        }
    }
    for (auto& extent : bounds) {
        if (extent) {
            const auto& lo = extent->minimum_;
            const auto& hi = extent->maximum_;
            extent->center_.Set(
                std::midpoint(lo.x_, hi.x_),
                std::midpoint(lo.y_, hi.y_),
                std::midpoint(lo.z_, hi.z_));
        }
    }
    return bounds;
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
    if (weights.size() != attributes_->morph_targets_.size()) {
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
        if (weight == 0 || attributes_->morph_targets_[index].positions_.empty()) {
            continue;
        }
        const auto& delta = attributes_->morph_position_bounds_[index];
        // Retain the draw when a driver may flush the coefficient itself before multiplication.
        if (!delta || std::abs(weight) < std::numeric_limits<float>::min()) {
            return std::nullopt;
        }
        const auto& a = delta->minimum_;
        const auto& b = delta->maximum_;
        // Extrapolated negative weights reverse which end supplies the lower bound.
        const auto first = glm::dvec3{a.x_, a.y_, a.z_} * weight;
        const auto last  = glm::dvec3{b.x_, b.y_, b.z_} * weight;
        low += glm::min(first, last);
        high += glm::max(first, last);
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
    if (glm::any(glm::greaterThanEqual(
            magnitude + error, glm::dvec3{std::numeric_limits<float>::max()}))) {
        return std::nullopt;
    }
    low -= error;
    high += error;
    const auto center = (low + high) * 0.5;
    return GeometryBounds{
        {   float(low.x),    float(low.y),    float(low.z)},
        {  float(high.x),   float(high.y),   float(high.z)},
        {float(center.x), float(center.y), float(center.z)}
    };
}

/**
 * @brief Publish its next draw range without rebuilding the geometry allocation.
 * @param first Source offset, clamped against the end of the geometry.
 * @param count Elements to retain beginning at first.
 */
void Geometry::SetDrawRange(std::uint32_t first, std::uint32_t count) const noexcept {
    const auto total = DrawElementCount();
    first            = std::min(first, total);
    // The open-ended range can follow a later replacement with more indices.
    if (count != DrawRange::all_) {
        count = std::min(count, total - first);
    }
    draw_range_.Store({first, count});
}

/**
 * @brief Recover the selected interval for this frame recording.
 * @return Range within the lifetime bounds of this geometry.
 */
DrawRange Geometry::GetDrawRange() const noexcept {
    auto range = draw_range_.Load();
    // Replacing an index stream can shorten the range stored by an earlier edit.
    const auto total = DrawElementCount();
    range.first_     = std::min(range.first_, total);
    range.count_     = std::min(range.count_, total - range.first_);
    return range;
}

/**
 * @brief Append the authored material interval without modifying geometry buffers.
 * @param first Source element at which the group starts.
 * @param count Number of elements in the group.
 * @param materialIndex Material array slot addressed by this interval.
 */
void Geometry::AddGroup(std::uint32_t first, std::uint32_t count, std::uint32_t materialIndex)
    const {
    groups_.push_back({
        {first, count},
        materialIndex
    });
}

/**
 * @brief Count the elements that are addressable through the public range API.
 * @return Source size in the common signed native draw-count domain.
 */
std::uint32_t Geometry::DrawElementCount() const noexcept {
    auto count = Vertices().size();
    if (!Indices().empty()) {
        count = attributes_->indices_.size() - unsigned(topology_ == PrimitiveTopology::LINE_LOOP);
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
Geometry::Geometry(std::vector<Vertex>&& triangles)
    : attributes_(std::make_shared<Detail::GeometryAttributes>()) {
    attributes_->vertices_ = std::move(triangles);
    if (attributes_->vertices_.empty() || attributes_->vertices_.size() % 3 != 0) {
        throw std::invalid_argument("Geometry requires complete triangles");
    }
    bounds_ = ComputeBounds(attributes_->vertices_, &Vertex::position_);
    PrepareRenderSnapshot();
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
    : attributes_(std::make_shared<Detail::GeometryAttributes>()) {
    attributes_->vertices_ = std::move(vertices);
    attributes_->indices_  = std::move(indices);
    if (attributes_->indices_.empty() || attributes_->indices_.size() % 3 != 0) {
        throw std::invalid_argument("Indexed geometry requires complete triangles");
    }
    if (std::ranges::any_of(attributes_->indices_, [this](auto index) {
            return index >= attributes_->vertices_.size();
        })) {
        throw std::invalid_argument("Geometry index is outside its vertex array");
    }
    bounds_ = ComputeBounds(attributes_->vertices_, &Vertex::position_);
    PrepareRenderSnapshot();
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
    if (attributes_->skin_.empty()) {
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
    : topology_(topology), attributes_(std::make_shared<Detail::GeometryAttributes>()) {
    auto& streams          = *attributes_;
    streams.vertices_      = std::move(vertices);
    streams.indices_       = std::move(indices);
    streams.skin_          = std::move(skin);
    streams.morph_targets_ = std::move(morphTargets);
    streams.secondary_uvs_ = std::move(secondaryUvs);
    streams.colors_        = std::move(colors);
    const auto count =
        streams.indices_.empty() ? streams.vertices_.size() : streams.indices_.size();
    const bool line = IsLine();
    // Native connected paths accept any length above one. Only independent groups use a divisor.
    const bool complete = line
                              ? count >= 2 && (UsesLineStrip() || count % 2 == 0)
                              : topology == PrimitiveTopology::TRIANGLES && count && count % 3 == 0;
    // An empty allocation is valid when an editable mesh or extracted line has no faces yet.
    const bool empty = (line || topology == PrimitiveTopology::TRIANGLES) && count == 0;
    if ((!complete && !empty) ||
        (!streams.skin_.empty() && (line || streams.vertices_.size() != streams.skin_.size())) ||
        (!streams.secondary_uvs_.empty() &&
         streams.secondary_uvs_.size() != streams.vertices_.size()) ||
        (!streams.colors_.empty() && streams.colors_.size() != streams.vertices_.size()) ||
        std::ranges::any_of(streams.indices_, [&streams](auto index) {
            return index >= streams.vertices_.size();
        })) {
        throw std::invalid_argument("Invalid geometry connectivity or attribute stream");
    }
    // Shader matrix loads address all four lanes, including joints with zero blend weight.
    for (const auto& vertex : streams.skin_) {
        for (const auto joint : vertex.joints_) {
            if (!(joint >= 0 && joint < Skin::capacity_) || joint != static_cast<unsigned>(joint)) {
                throw std::invalid_argument("Invalid geometry skin joint index");
            }
            streams.required_joint_count_ =
                std::max(streams.required_joint_count_, 1 + static_cast<unsigned>(joint));
        }
    }
    streams.skin_joint_bounds_ =
        BuildSkinJointBounds(streams.vertices_, streams.skin_, streams.required_joint_count_);
    if (streams.morph_targets_.size() > MorphWeights::capacity_) {
        throw std::length_error("Geometry has too many morph targets");
    }
    const auto matches = [&](const std::vector<Vec3>& deltas) {
        return deltas.empty() || deltas.size() == streams.vertices_.size();
    };
    bool hasColorMorph = false;
    for (auto& target : streams.morph_targets_) {
        if (!matches(target.positions_) || !matches(target.normals_) ||
            !matches(target.tangents_) ||
            (!target.colors_.empty() && target.colors_.size() != streams.vertices_.size())) {
            throw std::invalid_argument(
                "Morph position, normal, tangent and color streams must match the vertex count");
        }
        NormalizeAbsoluteMorph(target);
        /*
         * Relative normal and tangent channels bypass position bounds. Check them here
         * before a nonfinite vector can invalidate lighting on every linked instance.
         */
        const auto invalid = [](Vec3 v) {
            return !std::isfinite(v.x_) || !std::isfinite(v.y_) || !std::isfinite(v.z_);
        };
        if (std::ranges::any_of(target.normals_, invalid) ||
            std::ranges::any_of(target.tangents_, invalid) ||
            (line && std::ranges::any_of(target.positions_, invalid))) {
            throw std::invalid_argument("Morph vectors must be finite");
        }
        if (!line && !target.positions_.empty()) {
            // Backends may flush subnormal deltas before multiplication. Include both outcomes.
            const auto flushable = [](float component) {
                return std::abs(component) < std::numeric_limits<float>::min();
            };
            auto delta = ComputeBounds(target.positions_, std::identity{});
            if (delta) {
                const auto& a = delta->minimum_;
                const auto& b = delta->maximum_;
                delta->minimum_.Set(
                    flushable(a.x_) ? std::min(a.x_, 0.0f) : a.x_,
                    flushable(a.y_) ? std::min(a.y_, 0.0f) : a.y_,
                    flushable(a.z_) ? std::min(a.z_, 0.0f) : a.z_);
                delta->maximum_.Set(
                    flushable(b.x_) ? std::max(b.x_, 0.0f) : b.x_,
                    flushable(b.y_) ? std::max(b.y_, 0.0f) : b.y_,
                    flushable(b.z_) ? std::max(b.z_, 0.0f) : b.z_);
            } else {
                /*
                 * A nonempty stream without bounds contains a nonfinite value.
                 * Reuse this scan rather than validating every position twice.
                 */
                throw std::invalid_argument("Morph positions must be finite");
            }
            if (streams.morph_position_bounds_.empty()) {
                streams.morph_position_bounds_.resize(streams.morph_targets_.size());
            }
            const auto index = static_cast<std::size_t>(&target - streams.morph_targets_.data());
            streams.morph_position_bounds_[index] = delta;
        }
        if (std::ranges::any_of(target.colors_, [](const Color& color) {
                return !std::isfinite(color.r_) || !std::isfinite(color.g_) ||
                       !std::isfinite(color.b_) || !std::isfinite(color.a_);
            })) {
            throw std::invalid_argument("Vertex morph color deltas must be finite");
        }
        hasColorMorph |= !target.colors_.empty();
    }
    if (hasColorMorph && streams.colors_.empty()) {
        // Bind the same vertex-color input for a color target with the implicit white base.
        streams.colors_.assign(streams.vertices_.size(), Color{1, 1, 1, 1});
    }
    if (!line) {
        bounds_ = ComputeBounds(streams.vertices_, &Vertex::position_);
    } else if (!empty) {
        // Use original accessor bounds for transparent sorting regardless of index order.
        auto low  = streams.vertices_.front().position_;
        auto high = low;
        for (const auto& vertex : streams.vertices_) {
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
            if (streams.indices_.empty()) {
                streams.indices_.resize(count + 1);
                std::iota(streams.indices_.begin(), streams.indices_.end() - 1, std::uint32_t{0});
                streams.indices_.back() = 0;
            } else {
                const auto first = streams.indices_.front();
                streams.indices_.push_back(first);
            }
        }
    }
    PrepareRenderSnapshot();
}

/**
 * @brief Count the remaining base RGB contribution for absolute color blending.
 * @param weights Active coefficients in geometry target order.
 * @return Total authored absolute color weight.
 */
double Geometry::SumAbsoluteMorphColorWeights(std::span<const float> weights) const noexcept {
    double sum = 0;
    if (attributes_ && attributes_->absolute_morph_colors_.any()) {
        for (std::size_t index = 0; index < weights.size(); ++index) {
            if (attributes_->absolute_morph_colors_[index]) {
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
    const auto index = static_cast<std::size_t>(&target - attributes_->morph_targets_.data());
    attributes_->absolute_morph_targets_.set(index);
    attributes_->absolute_morph_colors_[index] = !target.colors_.empty();
    const bool pointCloud                      = !points_.empty();
    // A linear blend of deltas retains the base weight 1 - sum(weights) for each attribute.
    const auto subtract = [](std::vector<Vec3>& values, const auto& baseAt) {
        for (std::size_t index = 0; index < values.size(); ++index) {
            const Vec3 base  = baseAt(index);
            auto&      value = values[index];
            value            = {value.x_ - base.x_, value.y_ - base.y_, value.z_ - base.z_};
            if (!std::isfinite(value.x_) || !std::isfinite(value.y_) || !std::isfinite(value.z_)) {
                throw std::invalid_argument("Absolute morph vectors must produce finite deltas");
            }
        }
    };
    subtract(target.positions_, [&](std::size_t index) {
        return pointCloud ? points_[index].position_ : attributes_->vertices_[index].position_;
    });
    subtract(
        target.normals_, [&](std::size_t index) { return attributes_->vertices_[index].normal_; });
    subtract(target.tangents_, [&](std::size_t index) {
        return attributes_->vertices_[index].tangent_;
    });
    for (std::size_t index = 0; index < target.colors_.size(); ++index) {
        const Color base =
            pointCloud
                ? points_[index].color_
                : (attributes_->colors_.empty() ? Color{1, 1, 1, 1} : attributes_->colors_[index]);
        auto& value = target.colors_[index];
        value = {value.r_ - base.r_, value.g_ - base.g_, value.b_ - base.b_, value.a_ - base.a_};
    }
    target.relative_ = true;
}

/**
 * @brief Rebuild the immutable vertex snapshot and its culling data for a mesh edit.
 * @param replacement Finite replacement attributes with validated indices in the vertex array.
 * @param first First vertex to replace.
 * @return New geometry retaining material groups, draw ranges and deformation data.
 */
std::shared_ptr<const Geometry> Geometry::WithVertices(
    std::span<const Vertex> replacement,
    std::size_t             first) const {
    const auto count = Vertices().size();
    if (first > count || replacement.size() > count - first) {
        throw std::out_of_range("Vertex edit exceeds its geometry");
    }
    ValidateVertexAttributes(replacement);
    auto vertices = attributes_->vertices_;
    std::ranges::copy(replacement, vertices.begin() + first);
    return BuildVertexRevision(
        std::move(vertices),
        CopyAuthoredIndices(),
        std::vector{attributes_->secondary_uvs_},
        first,
        replacement.size());
}

/**
 * @brief Validate replacement streams before publishing any shared geometry state.
 * @param vertices Complete base attributes in the existing vertex order.
 * @param indices Index stream without the generated closing index of a line loop.
 * @param secondaryUvs Updated alternate texture coordinates or an empty stream.
 * @param first Beginning of the changed base range.
 * @param count Number of edited base vertices that can affect an absolute target.
 * @param colors Optional replacement stream borrowed during construction.
 * @return Complete geometry with preserved deformation and draw metadata.
 */
std::shared_ptr<const Geometry> Geometry::BuildVertexRevision(
    std::vector<Vertex>&&                 vertices,
    std::vector<std::uint32_t>&&          indices,
    std::vector<SecondaryUv>&&            secondaryUvs,
    std::size_t                           first,
    std::size_t                           count,
    std::optional<std::span<const Color>> colors) const {
    auto targets = attributes_->morph_targets_;
    if ((count != 0 || colors) && attributes_->absolute_morph_targets_.any()) {
        const auto rebase = [](float delta, float oldBase, float newBase) {
            const double value = double(delta) + double(oldBase) - double(newBase);
            if (!(std::abs(value) <= std::numeric_limits<float>::max())) {
                throw std::invalid_argument(
                    "A vertex edit produced an unbounded absolute Morph delta");
            }
            return static_cast<float>(value);
        };
        const auto rebaseStream = [&](std::vector<Vec3>& stream, Vec3 Vertex::* attribute) {
            if (stream.empty()) {
                return;
            }
            for (std::size_t offset = 0; offset < count; ++offset) {
                const auto  index   = first + offset;
                const Vec3& oldBase = attributes_->vertices_[index].*attribute;
                const Vec3& newBase = vertices[index].*attribute;
                auto&       delta   = stream[index];
                delta.Set(
                    rebase(delta.x_, oldBase.x_, newBase.x_),
                    rebase(delta.y_, oldBase.y_, newBase.y_),
                    rebase(delta.z_, oldBase.z_, newBase.z_));
            }
        };
        for (std::size_t index = 0; index < targets.size(); ++index) {
            // Relative targets follow the edited base. Absolute endpoints stay in local space.
            if (attributes_->absolute_morph_targets_[index]) {
                rebaseStream(targets[index].positions_, &Vertex::position_);
                rebaseStream(targets[index].normals_, &Vertex::normal_);
                rebaseStream(targets[index].tangents_, &Vertex::tangent_);
            }
            if (colors && attributes_->absolute_morph_colors_[index]) {
                auto& deltas = targets[index].colors_;
                for (std::size_t vertex = 0; vertex < deltas.size(); ++vertex) {
                    const auto& before = attributes_->colors_[vertex];
                    const auto& after  = (*colors)[vertex];
                    auto&       delta  = deltas[vertex];
                    delta              = {
                        rebase(delta.r_, before.r_, after.r_),
                        rebase(delta.g_, before.g_, after.g_),
                        rebase(delta.b_, before.b_, after.b_),
                        rebase(delta.a_, before.a_, after.a_)};
                }
            }
        }
    }
    auto updated = std::make_shared<Geometry>(
        topology_,
        std::move(vertices),
        std::move(indices),
        std::vector{attributes_->skin_},
        std::move(targets),
        std::move(secondaryUvs),
        colors ? std::vector<Color>(colors->begin(), colors->end())
               : std::vector{attributes_->colors_});
    updated->attributes_->color_layer_name_ = attributes_->color_layer_name_;
    updated->attributes_->uv_layer_name_    = attributes_->uv_layer_name_;
    // The copied target streams are already canonical. Carry their original blend semantics.
    updated->attributes_->absolute_morph_targets_ = attributes_->absolute_morph_targets_;
    updated->attributes_->absolute_morph_colors_  = attributes_->absolute_morph_colors_;
    updated->draw_range_                          = draw_range_;
    updated->groups_                              = groups_;
    return updated;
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
    if (!geometry_) {
        throw std::invalid_argument("Mesh requires triangle geometry");
    }
    ValidateGeometry(*geometry_);
    if (!geometry_->MorphTargets().empty()) {
        morph_weights_ = std::make_shared<MorphWeights>(geometry_->MorphTargets().size());
    }
}

/**
 * @brief Validate the triangle connectivity shared by all mesh subtypes.
 * @param geometry Candidate shared geometry.
 */
void Mesh::ValidateGeometry(const Geometry& geometry) const {
    if (geometry.Topology() != PrimitiveTopology::TRIANGLES) {
        throw std::invalid_argument("Mesh requires triangle geometry");
    }
}

/**
 * @brief Handle replacement for a mesh without geometry-dependent subclass state.
 */
void Mesh::OnGeometryReplaced() noexcept {
}

/**
 * @brief Publish replacement triangles while preserving the mesh's material and node settings.
 * @param geometry New geometry owner, retained by future draw packets.
 */
void Mesh::SetGeometry(std::shared_ptr<const Geometry> geometry) {
    if (!geometry) {
        throw std::invalid_argument("Mesh requires triangle geometry");
    }
    if (geometry == geometry_) {
        return;
    }
    ValidateGeometry(*geometry);
    const auto joints = geometry->RequiredJointCount();
    if (joints && skin_ && joints > skin_->joints_.size()) {
        throw std::invalid_argument("Mesh skin does not cover the replacement geometry joints");
    }
    std::shared_ptr<MorphWeights> weights;
    if (!geometry->MorphTargets().empty()) {
        weights = std::make_shared<MorphWeights>(geometry->MorphTargets().size());
    }
    // Finish validation and allocations before changing any visible mesh state.
    geometry_      = std::move(geometry);
    morph_weights_ = std::move(weights);
    if (!joints) {
        skin_.reset();
    }
    OnGeometryReplaced();
}

/**
 * @brief Publish complete geometry and weights together after validating all channels.
 * @param targets Authored targets in base vertex order.
 */
void Mesh::SetMorphTargets(std::span<const MorphTarget> targets) {
    if (!targets.empty() || !geometry_->MorphTargets().empty()) {
        SetGeometry(geometry_->WithMorphTargets(targets));
    }
}

/**
 * @brief Patch base vertices while preserving their index order, skin and Morph weight bindings.
 * @param vertices Replacement attributes in vertex order.
 * @param first Index at the start of the replacement range.
 */
void Mesh::SetVertices(std::span<const Vertex> vertices, std::size_t first) {
    if (first > geometry_->Vertices().size()) {
        throw std::out_of_range("Mesh vertex edit exceeds its geometry");
    }
    if (vertices.empty()) {
        return;
    }
    auto edited = geometry_->WithVertices(vertices, first);
    ValidateGeometry(*edited);
    // Submitted frames retain their current geometry and any native buffers tied to it.
    geometry_ = std::move(edited);
}

/**
 * @brief Replace group materials with one material over the current geometry draw range.
 * @param material Surface to copy before releasing any material slots it may alias.
 */
void Mesh::SetMaterial(const MeshMaterial& material) {
    MeshMaterial copy{material};
    material_ = std::move(copy);
    shared_material_.reset();
    materials_.clear();
}

/**
 * @brief Share one material over the geometry's current draw range.
 * @param material Shared surface editable before the next scene recording.
 */
void Mesh::SetMaterial(const std::shared_ptr<MeshMaterial>& material) {
    if (!material) {
        throw std::invalid_argument("Mesh requires a valid material handle");
    }
    shared_material_ = material;
    materials_.clear();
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

/**
 * @brief Resolve the authored name before changing the current pose.
 * @param name Case-sensitive target name.
 * @param weight Finite influence for the selected target.
 */
void Mesh::SetMorphWeight(std::string_view name, float weight) {
    const auto index = GetMorphTargetIndex(name);
    if (!index) {
        throw std::out_of_range("Unknown Mesh morph target");
    }
    SetMorphWeight(*index, weight);
}

}  // namespace XOS::Nerion
