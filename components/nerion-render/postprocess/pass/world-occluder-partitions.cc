/**
 * @file world-occluder-partitions.cc
 * @brief Build deterministic spatial batches without approximating or re-triangulating geometry.
 */

#include "world-occluder-partitions.h"

#include <glm/common.hpp>

#include <algorithm>
#include <unordered_map>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Interleave ten integer bits with empty slots for two other spatial axes.
 * @param value Grid coordinate from zero through 1023.
 * @return Bits in positions 0, 3, 6 and so on.
 */
std::uint32_t SpreadCoordinate(std::uint32_t value) noexcept {
    value = (value | value << 16) & 0x030000ffu;
    value = (value | value << 8) & 0x0300f00fu;
    value = (value | value << 4) & 0x030c30c3u;
    return (value | value << 2) & 0x09249249u;
}

/**
 * @brief Produce a spatially coherent key without altering source positions.
 * @param point Triangle centroid in local coordinates.
 * @param low Lower mesh bound in local coordinates.
 * @param extent Mesh extent along every axis.
 * @return Morton key used only to order the exact triangles.
 */
std::uint32_t
SpatialKey(const glm::dvec3& point, const glm::dvec3& low, const glm::dvec3& extent) noexcept {
    const auto coordinate = [&](glm::length_t axis) {
        // A flat axis adds no ordering information and must not divide by zero.
        const double fraction = extent[axis] > 0 ? (point[axis] - low[axis]) / extent[axis] : 0.0;
        return static_cast<std::uint32_t>(std::clamp(fraction, 0.0, 1.0) * 1023.0);
    };
    return SpreadCoordinate(coordinate(0)) | (SpreadCoordinate(coordinate(1)) << 1) |
           (SpreadCoordinate(coordinate(2)) << 2);
}

}  // namespace

/**
 * @brief Reuse or build a partition with stable ordering for identical published geometry.
 * @param draw Recorded triangle mesh and exact index or vertex range to partition.
 * @return Borrowed remap and vertex order, invalidated by another cache access.
 */
WorldOccluderPartitions::Partition WorldOccluderPartitions::Access(const Draw& draw) {
    const auto range = draw.NativeRange();
    const auto match = std::ranges::find_if(entries_, [&](const Entry& entry) {
        return entry.range_ == range && entry.geometry_.lock() == draw.geometry_;
    });
    if (match != entries_.end()) {
        // Move only vector handles on a hit. Their storage stays intact for the caller.
        std::rotate(match, match + 1, entries_.end());
        return {entries_.back().vertices_, entries_.back().corners_};
    }

    const auto vertices = draw.geometry_->Vertices();
    const auto indices  = draw.geometry_->Indices();
    const auto count    = range.count_ / 3;
    const auto vertexAt = [&](std::uint32_t element) {
        return indices.empty() ? element : indices[element];
    };
    const auto positionOf = [&](std::uint32_t element) {
        const auto& point = vertices[vertexAt(element)].position_;
        return glm::dvec3{point.x_, point.y_, point.z_};
    };
    const auto&      bounds = *draw.geometry_->LocalBounds();
    const glm::dvec3 low{bounds.minimum_.x_, bounds.minimum_.y_, bounds.minimum_.z_};
    const glm::dvec3 high{bounds.maximum_.x_, bounds.maximum_.y_, bounds.maximum_.z_};
    const auto       extent = high - low;

    // The source element breaks ties deterministically when several triangles share a cell.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> order;
    order.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index) {
        const auto first = range.first_ + index * 3;
        const auto center =
            (positionOf(first) + positionOf(first + 1) + positionOf(first + 2)) / 3.0;
        order.emplace_back(SpatialKey(center, low, extent), first);
    }
    std::ranges::sort(order);

    // Evaluate each referenced vertex only once per pose, even when several leaves use it.
    Entry entry{.geometry_ = draw.geometry_, .range_ = range};
    std::unordered_map<std::uint32_t, std::uint32_t> remap;
    remap.reserve(std::min(vertices.size(), static_cast<std::size_t>(count) * 3));
    entry.corners_.reserve(order.size() * 3);
    for (const auto& item : order) {
        for (std::uint32_t corner = 0; corner < 3; ++corner) {
            const auto vertex = vertexAt(item.second + corner);
            const auto [it, inserted] =
                remap.try_emplace(vertex, static_cast<std::uint32_t>(entry.vertices_.size()));
            if (inserted) {
                entry.vertices_.push_back(vertex);
            }
            entry.corners_.push_back(it->second);
        }
    }

    // Retire stale versions first. A live skinned asset still shares one cached order per range.
    std::erase_if(entries_, [](const Entry& cached) { return cached.geometry_.expired(); });
    constexpr std::size_t kCapacity = 24;
    if (entries_.size() == kCapacity) {
        entries_.erase(entries_.begin());
    }
    entries_.push_back(std::move(entry));
    return {entries_.back().vertices_, entries_.back().corners_};
}

/**
 * @brief Reuse exact world positions only if both absolute offset domains still match.
 * @details Access already checked the geometry generation and the recorded draw range.
 */
bool WorldOccluderPartitions::RestoreRigid(
    const Draw&             draw,
    std::vector<glm::vec4>& nodes,
    std::vector<glm::vec4>& triangles) const {
    if (entries_.empty()) {
        return false;
    }
    const auto& entry = entries_.back();
    if (!entry.placement_ || *entry.placement_ != draw.model_ || entry.node_base_ != nodes.size() ||
        entry.corner_base_ != triangles.size() || entry.range_ != draw.NativeRange() ||
        entry.geometry_.lock() != draw.geometry_ || !draw.Morph().empty() ||
        !draw.Palette().empty()) {
        return false;
    }
    nodes.insert(nodes.end(), entry.nodes_.begin(), entry.nodes_.end());
    triangles.insert(triangles.end(), entry.triangles_.begin(), entry.triangles_.end());
    return true;
}

/**
 * @brief Publish the new placement only after both copies complete successfully.
 * @details An allocation failure must not leave old transform metadata on new geometry.
 */
void WorldOccluderPartitions::RememberRigid(
    const Draw&                draw,
    std::span<const glm::vec4> nodes,
    std::span<const glm::vec4> triangles,
    std::size_t                nodeBase,
    std::size_t                cornerBase) {
    if (entries_.empty() || nodeBase >= nodes.size() || cornerBase >= triangles.size() ||
        !draw.Morph().empty() || !draw.Palette().empty()) {
        return;
    }
    auto& entry = entries_.back();
    if (entry.range_ != draw.NativeRange() || entry.geometry_.lock() != draw.geometry_) {
        return;
    }
    entry.placement_.reset();
    entry.nodes_.assign(nodes.begin() + nodeBase, nodes.end());
    entry.triangles_.assign(triangles.begin() + cornerBase, triangles.end());
    entry.node_base_   = nodeBase;
    entry.corner_base_ = cornerBase;
    entry.placement_   = draw.model_;
}

}  // namespace XOS::Nerion::Detail
