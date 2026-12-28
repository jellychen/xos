/**
 * @file stitch-record.cc
 * @brief Carries displaced planar trims through vertex compaction and orientation changes.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#include "planar-stitch.h"

#include <memory>

namespace XOS::TS::Solid::Detail {

namespace {
using Index = std::uint32_t;

/**
 * @brief Packs a directed face and vertex reference without sorting.
 * @param face Owner face.
 * @param vertex Local vertex.
 * @return Unique trim corner in a valid planar shell.
 */
std::uint64_t Corner(Index face, Index vertex) noexcept {
    return (std::uint64_t(face) << 32) | vertex;
}
}

/**
 * @brief Preserves original trims while applying the final vertex renumbering.
 * @param parent Surviving vertex for each source vertex.
 * @param compact New dense index for each survivor.
 * @param ranks Traversal position of each incoming vertex.
 * @return False on a collapsed face corner.
 */
bool PlanarStitch::Remap(
    std::span<const Index> parent,
    std::span<const Index> compact,
    std::span<const Index> ranks) {
    decltype(displaced_)  retained;
    decltype(parameters_) parameters;
    decltype(order_)      priority;
    /* Even a zero-gap pass fixes the incidence order for later joins. */
    priority.reserve(edges_.size() * 2);
    for (Index i = 0; i < faces_.size(); ++i) {
        auto& face = faces_[i];
        for (std::size_t h = 0; h <= face.holes_.size(); ++h) {
            auto& ring = h ? face.holes_[h - 1] : face.outer_;
            for (auto& v : ring) {
                auto point = points_[v];
                if (!displaced_.empty()) {
                    const auto it = displaced_.find(Corner(i, v));
                    if (it != displaced_.end()) {
                        point = it->second;
                    }
                }
                const auto root = parent[v];
                const auto from = Corner(i, v);
                const auto to   = Corner(i, compact[root]);
                if (!parameters_.empty()) {
                    const auto it = parameters_.find(from);
                    if (it != parameters_.end()) {
                        parameters.emplace(to, it->second);
                    }
                }
                const auto it   = order_.find(from);
                const auto old  = it == order_.end() ? 0 : it->second;
                const auto rank = root == v ? 0 : ranks[v];
                priority.emplace(to, (std::uint64_t(rank) << 32) | (old >> 32));
                v = compact[root];
                if (point != points_[root] && !retained.emplace(Corner(i, v), point).second) {
                    return false;
                }
            }
        }
    }
    /*
     * Reuse the split-line nodes while renumbering both endpoints. A
     * duplicate on one face would represent a collapsed or repeated edge.
     */
    decltype(lines_) spans;
    while (!lines_.empty()) {
        auto       node   = lines_.extract(lines_.begin());
        const auto edge   = node.key().second;
        node.key().second = Key(compact[parent[Index(edge >> 32)]], compact[parent[Index(edge)]]);
        if (!spans.insert(std::move(node)).inserted) {
            return false;
        }
    }
    lines_.swap(spans);
    displaced_.swap(retained);
    parameters_.swap(parameters);
    order_.swap(priority);
    return true;
}

/**
 * @brief Publishes the closed shell with its retained geometry.
 * @return Verified solid or a failed construction.
 */
Body PlanarStitch::Finish() {
    auto                       seams = std::make_shared<PlanarSeams>();
    std::vector<std::uint64_t> priority;
    if (!displaced_.empty() || !parameters_.empty() || !lines_.empty()) {
        priority.reserve(edges_.size() * 2);
        seams->radii_ = std::move(radii_);
        seams->corners_.reserve(edges_.size() * 2);
        for (Index i = 0; i < faces_.size(); ++i) {
            const auto& face = faces_[i];
            for (std::size_t h = 0; h <= face.holes_.size(); ++h) {
                const auto& ring = h ? face.holes_[h - 1] : face.outer_;
                for (const auto v : ring) {
                    const auto key  = Corner(i, v);
                    const auto rank = order_.find(key);
                    priority.push_back(rank == order_.end() ? 0 : rank->second);
                    const auto uv = parameters_.find(key);
                    if (uv != parameters_.end()) {
                        auto value = uv->second;
                        if (face.reversed_) {
                            value.y = -value.y;
                        }
                        seams->parameters_.emplace_back(Index(seams->corners_.size()), value);
                    }
                    const auto it = displaced_.find(key);
                    seams->corners_.push_back(it == displaced_.end() ? points_[v] : it->second);
                }
            }
        }
    }
    auto body = Body::BuildFaces(points_, faces_, {}, seams);
    if (body && !seams->Corners().empty()) {
        const auto& shell = body.Shell();
        seams->Select(shell, priority);
        if (!lines_.empty()) {
            for (Index i = 0; i < shell.uses_.size(); ++i) {
                if (!seams->primary_[i]) {
                    continue;
                }
                const auto& use  = shell.uses_[i];
                const auto  face = shell.loops_[use.loop_].face_;
                const auto  it =
                    lines_.find({face, Key(use.vertex_, shell.uses_[use.next_].vertex_)});
                if (it != lines_.end()) {
                    seams->lines_.emplace_back(i, it->second);
                }
            }
        }
        if ((!displaced_.empty() || !parameters_.empty()) &&
            seams->Resolve(shell, bounds_, turned_)) {
            return Body::BuildFaces(points_, faces_, {}, seams);
        }
    }
    return body;
}

}
