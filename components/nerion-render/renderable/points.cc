/**
 * @file points.cc
 * @brief Validates point geometry and owns one scene instance's material.
 */

#include "points.h"
#include "../scene/mesh.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Share a live pose across two different vertex layouts.
 * @param mesh Source triangle geometry and weights.
 * @param material Sprite appearance.
 * @param useVertexUvs Select authored coordinates for textured sprites.
 */
Points::Points(const Mesh& mesh, const PointsMaterial& material, bool useVertexUvs)
    : material_(material),
      geometry_(mesh.GetGeometry()->ToPoints(useVertexUvs)),
      morph_weights_(mesh.GetMorphWeights()) {
}

namespace {

/**
 * @brief Join two finite extents and cache their midpoint for sorting.
 * @param minimum Lower corner of the union.
 * @param maximum Upper corner of the union.
 * @return Finite geometry bounds.
 */
GeometryBounds PointBounds(Vec3 minimum, Vec3 maximum) noexcept {
    return {
        minimum,
        maximum,
        {std::midpoint(minimum.x_, maximum.x_),
          std::midpoint(minimum.y_, maximum.y_),
          std::midpoint(minimum.z_, maximum.z_)}
    };
}

/**
 * @brief Compute componentwise minima for two point-bound corners.
 * @param a First corner.
 * @param b Second corner.
 * @return Lower corner of their bounding box.
 */
Vec3 Minimum(Vec3 a, Vec3 b) noexcept {
    return {std::min(a.x_, b.x_), std::min(a.y_, b.y_), std::min(a.z_, b.z_)};
}

/**
 * @brief Compute componentwise maxima for two point-bound corners.
 * @param a First corner.
 * @param b Second corner.
 * @return Upper corner of their bounding box.
 */
Vec3 Maximum(Vec3 a, Vec3 b) noexcept {
    return {std::max(a.x_, b.x_), std::max(a.y_, b.y_), std::max(a.z_, b.z_)};
}

/**
 * @brief Validate points and bound the source pages without modifying their authored order.
 * @param points Nonempty point data in draw order.
 * @param tree Output hierarchy, empty for a single leaf.
 * @return Whole cloud bounds used by the rasterizer and the transparent sort.
 */
GeometryBounds BuildPointBounds(
    std::span<const PointVertex> points,
    std::vector<GeometryBounds>& tree) {
    constexpr auto kPageSize = Geometry::kPointBoundsPageSize;
    const auto     pages     = (points.size() - 1) / kPageSize + 1;
    const auto     firstLeaf = std::bit_ceil(pages) - 1;
    if (firstLeaf) {
        tree.resize(2 * firstLeaf + 1);
    }
    auto minimum = points.front().position_;
    auto maximum = minimum;
    for (std::size_t page = 0; page < pages; ++page) {
        const auto first = page * kPageSize;
        const auto count = std::min<std::size_t>(kPageSize, points.size() - first);
        minimum = maximum = points[first].position_;
        for (const auto& point : points.subspan(first, count)) {
            const auto p = point.position_;
            if (!std::isfinite(p.x_) || !std::isfinite(p.y_) || !std::isfinite(p.z_)) {
                throw std::invalid_argument("Point positions must be finite");
            }
            minimum = Minimum(minimum, p);
            maximum = Maximum(maximum, p);
        }
        if (firstLeaf) {
            tree[firstLeaf + page] = PointBounds(minimum, maximum);
        }
    }
    if (tree.empty()) {
        return PointBounds(minimum, maximum);
    }

    // A complete tree avoids storing child indices. Padding leaves repeat the last bound
    // and never produce a draw because traversal intersects the authored interval.
    std::fill(tree.begin() + firstLeaf + pages, tree.end(), tree[firstLeaf + pages - 1]);
    for (auto child = firstLeaf; child > 0; --child) {
        const auto  parent = child - 1;
        const auto& left   = tree[2 * parent + 1];
        const auto& right  = tree[2 * parent + 2];
        tree[parent]       = PointBounds(
            Minimum(left.minimum_, right.minimum_), Maximum(left.maximum_, right.maximum_));
    }
    return tree.front();
}

}  // namespace

/**
 * @brief Store point positions and colors with no authored texture coordinates.
 * @param points Interleaved point positions and linear colors.
 */
Geometry::Geometry(std::vector<PointVertex>&& points) : Geometry(std::move(points), {}) {
}

/**
 * @brief Store one immutable vertex record per native point instance.
 * @param points Interleaved point positions and linear colors.
 * @param pointUvs Optional top-down texture coordinates, one per point.
 * @throws std::invalid_argument If the list is empty or the positions or UVs are invalid.
 * @throws std::length_error If its count cannot be represented on all backends.
 */
Geometry::Geometry(std::vector<PointVertex>&& points, std::vector<Vec2>&& pointUvs)
    : Geometry(std::move(points), std::move(pointUvs), {}) {
}

/**
 * @brief Validate and cache immutable base point streams and optional morph deltas.
 * @param points Interleaved point positions and linear colors.
 * @param pointUvs Optional top-down texture coordinates, one per point.
 * @param morphTargets Relative or absolute positions and linear RGBA in the base vertex order.
 * @throws std::invalid_argument If the point streams disagree or contain nonfinite data.
 * @throws std::length_error If the point or target count exceeds the backend limit.
 */
Geometry::Geometry(
    std::vector<PointVertex>&& points,
    std::vector<Vec2>&&        pointUvs,
    std::vector<MorphTarget>&& morphTargets)
    : topology_(PrimitiveTopology::POINTS),
      points_(std::move(points)),
      point_uvs_(std::move(pointUvs)) {
    if (!morphTargets.empty()) {
        attributes_                 = std::make_shared<Detail::GeometryAttributes>();
        attributes_->morph_targets_ = std::move(morphTargets);
    }
    if (points_.empty()) {
        throw std::invalid_argument("Point geometry must contain at least one point");
    }
    if (points_.size() > std::size_t(std::numeric_limits<int>::max())) {
        throw std::length_error("Point geometry exceeds the native instance count");
    }
    // Keep the color and UV streams aligned with the submitted vertex even for indexed imports.
    if (!point_uvs_.empty() &&
        (point_uvs_.size() != points_.size() || std::ranges::any_of(point_uvs_, [](Vec2 uv) {
             return !std::isfinite(uv.x_) || !std::isfinite(uv.y_);
         }))) {
        throw std::invalid_argument("Point geometry requires one finite UV per point");
    }
    if (MorphTargets().size() > MorphWeights::capacity_) {
        throw std::length_error("Point geometry has too many morph targets");
    }
    // Every nonempty target stream addresses the same vertex order as the base draw.
    for (auto& target :
         attributes_ ? std::span{attributes_->morph_targets_} : std::span<MorphTarget>{}) {
        if ((!target.positions_.empty() && target.positions_.size() != points_.size()) ||
            (!target.colors_.empty() && target.colors_.size() != points_.size()) ||
            !target.normals_.empty() || !target.tangents_.empty()) {
            throw std::invalid_argument(
                "Point morph positions and colors must match the point count");
        }
        NormalizeAbsoluteMorph(target);
        if (std::ranges::any_of(
                target.positions_,
                [](Vec3 delta) {
                    return !std::isfinite(delta.x_) || !std::isfinite(delta.y_) ||
                           !std::isfinite(delta.z_);
                }) ||
            std::ranges::any_of(target.colors_, [](Color delta) {
                return !std::isfinite(delta.r_) || !std::isfinite(delta.g_) ||
                       !std::isfinite(delta.b_) || !std::isfinite(delta.a_);
            })) {
            throw std::invalid_argument("Point morph deltas must be finite");
        }
    }
    bounds_           = BuildPointBounds(points_, point_bounds_tree_);
    primitive_center_ = bounds_->center_;
}

/**
 * @brief Retain immutable point data and copy the instance's material settings.
 * @param geometry Geometry containing packed point vertices.
 * @param material Per-instance sprite shading parameters.
 * @throws std::invalid_argument If geometry does not contain point data.
 */
Points::Points(std::shared_ptr<const Geometry> geometry, const PointsMaterial& material)
    : material_(material), geometry_(std::move(geometry)) {
    if (!geometry_ || geometry_->PointVertices().empty()) {
        throw std::invalid_argument("Points requires point geometry");
    }
    if (!geometry_->MorphTargets().empty()) {
        morph_weights_ = std::make_shared<MorphWeights>(geometry_->MorphTargets().size());
    }
}

/**
 * @brief Resolve the index of an authored target in the shared geometry.
 * @param name Case-sensitive name associated with a target.
 * @return The first matching index or an empty result if absent.
 */
std::optional<std::size_t> Points::GetMorphTargetIndex(std::string_view name) const noexcept {
    const auto targets = geometry_->MorphTargets();
    const auto found   = std::ranges::find(targets, name, &MorphTarget::name_);
    return found == targets.end() ? std::nullopt
                                  : std::optional<std::size_t>(found - targets.begin());
}

/**
 * @brief Update the target in this instance's animation state.
 * @param target Zero-based index of the influence to update.
 * @param weight Finite relative weight supplied by the application.
 * @throws std::out_of_range If this geometry has no target at that index.
 * @throws std::invalid_argument If the weight is not finite.
 */
void Points::SetMorphWeight(std::size_t target, float weight) {
    if (!morph_weights_) {
        throw std::out_of_range("Points has no morph targets");
    }
    morph_weights_->Set(target, weight);
}

/**
 * @brief Bind a shared set of influences after checking the target count.
 * @param weights Nonnull animation state in geometry target order.
 * @throws std::invalid_argument If the weight count does not match.
 */
void Points::SetMorphWeights(const std::shared_ptr<MorphWeights>& weights) {
    if (!weights || weights->Values().size() != geometry_->MorphTargets().size()) {
        throw std::invalid_argument("Morph weights must match point geometry");
    }
    morph_weights_ = weights;
}

/**
 * @brief Resolve the authored name before changing the current pose.
 * @param name Case-sensitive target name.
 * @param weight Finite influence for the selected target.
 */
void Points::SetMorphWeight(std::string_view name, float weight) {
    const auto index = GetMorphTargetIndex(name);
    if (!index) {
        throw std::out_of_range("Unknown Points morph target");
    }
    SetMorphWeight(*index, weight);
}

}  // namespace XOS::Nerion
