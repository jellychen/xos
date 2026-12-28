/**
 * @file body-assembly.cc
 * @brief Detaches a checked planar body into stable editable slots.
 * @details C++20 adaptation of SolidCraft and SolidCore. See solid/NOTICE.
 */

#include "body-assembly.h"

#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Keeps support axes, positive edge directions and each individual trim.
 * @param source Existing single-shell native record.
 * @return Independent planar assembly on success.
 */
std::optional<BodyAssembly> BodyAssembly::FromRecord(const BodyRecord& source) {
    const auto& shell = source.shell_;
    if (WorkScope::Cancelled() || shell.geometry_ || shell.seams_ ||
        source.vertex_tolerances_.size() != shell.vertices_.size() || !shell.IsClosedManifold()) {
        return {};
    }

    BodyAssembly result;
    result.vertices_          = shell.vertices_;
    result.vertex_tolerances_ = source.vertex_tolerances_;
    result.edges_.reserve(shell.edges_.size());
    result.faces_.reserve(shell.faces_.size());
    for (const auto pair : shell.edges_) {
        const glm::uvec2 endpoints{shell.uses_[pair.x].vertex_, shell.uses_[pair.y].vertex_};
        result.edges_.push_back({endpoints, static_cast<std::uint32_t>(result.edges_.size())});
    }
    for (const auto& src : shell.faces_) {
        if (WorkScope::Cancelled()) {
            return {};
        }
        AssemblyFace face;
        face.plane_ = src.plane_;
        face.loops_.reserve(src.size_);
        glm::dvec2 low(std::numeric_limits<double>::max());
        glm::dvec2 high(-std::numeric_limits<double>::max());
        for (std::uint32_t l = 0; l < src.size_; ++l) {
            const auto& loop = shell.loops_[src.first_ + l];
            auto&       ring = face.loops_.emplace_back();
            ring.reserve(loop.size_);
            for (std::uint32_t i = 0; i < loop.size_; ++i) {
                const auto  k       = loop.first_ + i;
                const auto& use     = shell.uses_[k];
                const auto  uv      = use.uv_;
                const auto  next    = shell.uses_[use.next_].uv_;
                const bool  forward = shell.edges_[use.edge_].x == k;
                low                 = glm::min(low, uv);
                high                = glm::max(high, uv);
                ring.push_back({
                    use.edge_, forward, forward ? std::array{  uv, next}
                        : std::array{next,   uv}
                });
            }
        }
        face.domain_ = std::array{low, high};
        result.faces_.push_back(std::move(face));
    }
    return result;
}

/**
 * @brief Appends position and tolerance in matching slots.
 * @param point New vertex in world coordinates.
 * @return New index or no value for nonfinite coordinates.
 */
std::optional<std::uint32_t> BodyAssembly::Vertex(glm::dvec3 point) {
    if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z) ||
        vertices_.size() >= UINT32_MAX || vertices_.size() != vertex_tolerances_.size()) {
        return {};
    }
    vertices_.push_back(point);
    try {
        vertex_tolerances_.push_back(tolerance_);
    } catch (...) {
        vertices_.pop_back();
        throw;
    }
    return static_cast<std::uint32_t>(vertices_.size() - 1);
}

/**
 * @brief Adds a positive line segment with unit parameter interval.
 * @param a Start vertex.
 * @param b End vertex.
 * @return Stable edge number on success.
 */
std::optional<std::uint32_t> BodyAssembly::Line(std::uint32_t a, std::uint32_t b) {
    if (a >= vertices_.size() || b >= vertices_.size() || edges_.size() >= UINT32_MAX ||
        !(tolerance_ > 0. && glm::length(vertices_[a] - vertices_[b]) > tolerance_)) {
        return {};
    }
    edges_.push_back({
        {a, b}
    });
    return static_cast<std::uint32_t>(edges_.size() - 1);
}

/**
 * @brief Copies the root sources of a parent edge to a new edge.
 * @param edge New segment.
 * @param parent Source or intermediate edge.
 */
void BodyAssembly::Piece(std::uint32_t edge, std::uint32_t parent) {
    if (edge >= edges_.size() || parent >= edges_.size()) {
        return;
    }
    auto&       roots  = edges_[edge].pieces_;
    const auto& from   = edges_[parent];
    const auto  append = [&](std::uint32_t id) {
        if (std::ranges::find(roots, id) == roots.end()) {
            roots.push_back(id);
        }
    };
    if (from.source_) {
        append(*from.source_);
    } else if (edge != parent) {
        for (const auto id : from.pieces_) {
            append(id);
        }
    }
}

/**
 * @brief Looks up a pair of indices in outward walk order.
 * @param use Directed segment.
 * @return Empty if the segment no longer exists.
 */
std::optional<glm::uvec2> BodyAssembly::Ends(const AssemblyUse& use) const noexcept {
    if (use.edge_ >= edges_.size()) {
        return {};
    }
    const auto pair = edges_[use.edge_].vertices_;
    return use.forward_ ? pair : glm::uvec2{pair.y, pair.x};
}

/**
 * @brief Reverses each use and the order of uses, preserving all supplied pcurves.
 * @param loop Exterior or interior ring.
 */
void BodyAssembly::Reverse(std::span<AssemblyUse> loop) noexcept {
    std::ranges::reverse(loop);
    for (auto& use : loop) {
        use.forward_ = !use.forward_;
    }
}

}
