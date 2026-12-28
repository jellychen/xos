/**
 * @file network.cc
 * @brief Validates skeletons and propagates rotation-minimizing frames.
 */

#include "network.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

#include <glm/geometric.hpp>

namespace XOS::TS::Skin::Detail {

/**
 * @brief Binds the skeleton and allocator for a single build.
 * @param graph Stable source geometry.
 * @param memory Non-null allocator that outlives this index.
 */
Network::Network(const Graph& graph, std::pmr::memory_resource* memory)
    : graph_(graph), ports_(memory), offsets_(memory), indices_(memory) {
}

/**
 * @brief Returns indices of all ports outgoing from one node.
 * @param node Valid source node index.
 * @return Borrowed contiguous port IDs, valid for the remaining build.
 */
std::span<const uint32_t> Network::Incident(uint32_t node) const noexcept {
    return {indices_.data() + offsets_[node], offsets_[node + 1] - offsets_[node]};
}

namespace {

/**
 * @brief Rotates a transverse vector between two unit directions along the shorter arc.
 * @param x Unit axis perpendicular to from.
 * @param from Incoming direction.
 * @param to Outgoing direction.
 * @return Unit transverse axis, choosing a half turn about x for a reversal.
 */
glm::dvec3 Transport(glm::dvec3 x, glm::dvec3 from, glm::dvec3 to) {
    /*
     * The bisector formula becomes singular near an exact reversal.
     * A final projection also removes drift on long paths.
     */
    const double divisor = 1 + glm::dot(from, to);
    if (divisor > 1e-10) {
        x -= (from + to) * (glm::dot(x, to) / divisor);
    }
    return glm::normalize(x - to * glm::dot(x, to));
}

/**
 * @brief Chooses a deterministic initial section axis.
 * @param axis Unit tangent.
 * @return Projected world X, or world Y near the X poles.
 */
glm::dvec3 Initial(glm::dvec3 axis) {
    /*
     * Keep world X aligned on vertical stems.
     */
    const glm::dvec3 reference = std::abs(axis.x) < 0.9 ? glm::dvec3(1, 0, 0) : glm::dvec3(0, 1, 0);
    return glm::normalize(reference - axis * glm::dot(reference, axis));
}

}

/**
 * @brief Builds a compact edge index, rejects duplicate neighbors and visits each node once.
 * @return True when all components have valid sections and incident edges.
 */
bool Network::Prepare() {
    /*
     * The finite float range is the publication limit even though frame math uses doubles.
     */
    const auto&      nodes  = graph_.nodes_;
    const auto&      edges  = graph_.edges_;
    constexpr double kLimit = std::numeric_limits<float>::max();
    if (edges.empty() || edges.size() >= UINT32_MAX / 2 || nodes.size() > edges.size() * 2) {
        return false;
    }
    for (const auto& node : nodes) {
        for (int i = 0; i < 3; ++i) {
            if (!(std::abs(node.position_[i]) <= kLimit)) {
                return false;
            }
        }
        for (int i = 0; i < 2; ++i) {
            if (!(node.radius_[i] > 0 && node.radius_[i] <= kLimit)) {
                return false;
            }
        }
    }

    /*
     * Cumulative end offsets become start offsets by filling each bucket backwards.
     */
    offsets_.resize(nodes.size() + 1);
    ports_.reserve(2 * edges.size());
    for (auto edge : edges) {
        if (edge.x >= nodes.size() || edge.y >= nodes.size()) {
            return false;
        }

        /*
         * Coincident endpoints cannot define a tangent, even with distinct IDs.
         */
        const auto   delta  = nodes[edge.y].position_ - nodes[edge.x].position_;
        const double length = glm::length(delta);
        if (!(length > 0) ||
            glm::vec3(nodes[edge.x].position_) == glm::vec3(nodes[edge.y].position_)) {
            return false;
        }
        ports_.push_back({delta / length, {}, edge.y});
        ports_.push_back({-delta / length, {}, edge.x});
        ++offsets_[edge.x];
        ++offsets_[edge.y];
    }
    std::partial_sum(offsets_.begin(), offsets_.end(), offsets_.begin());
    indices_.resize(ports_.size());
    for (uint32_t i = uint32_t(ports_.size()); i > 0; --i) {
        indices_[--offsets_[ports_[(i - 1) ^ 1].neighbor_]] = i - 1;
    }

    /*
     * Node IDs double as generation stamps. Reverse duplicates hit the same bucket.
     */
    auto*                      memory = ports_.get_allocator().resource();
    std::pmr::vector<uint32_t> parent(nodes.size(), UINT32_MAX, memory);
    for (uint32_t i = 0; i < nodes.size(); ++i) {
        if (Incident(i).empty()) {
            return false;
        }
        for (auto id : Incident(i)) {
            auto& stamp = parent[ports_[id].neighbor_];
            if (stamp == i) {
                return false;
            }
            stamp = i;
        }
    }

    /*
     * A visited node keeps its incoming frame. Closing edges are aligned when stitching.
     */
    std::fill(parent.begin(), parent.end(), UINT32_MAX);
    std::pmr::vector<uint32_t> queue(memory);
    queue.reserve(nodes.size());
    for (uint32_t root = 0; root < nodes.size(); ++root) {
        if (parent[root] != UINT32_MAX) {
            continue;
        }
        ++components_;
        queue.clear();
        queue.push_back(root);
        parent[root] = Incident(root).front();
        for (size_t cursor = 0; cursor < queue.size(); ++cursor) {
            /*
             * At the root use its first branch. At all other nodes follow the arrival port.
             */
            const auto  node     = queue[cursor];
            const auto& incoming = ports_[parent[node]];
            const auto  tangent  = incoming.axis_;
            const auto  x        = node == root ? Initial(tangent) : incoming.across_;
            for (auto id : Incident(node)) {
                auto& port   = ports_[id];
                port.across_ = Transport(x, tangent, port.axis_);
                if (parent[port.neighbor_] == UINT32_MAX) {
                    parent[port.neighbor_] = id;
                    queue.push_back(port.neighbor_);
                }
            }
        }
    }
    return true;
}

}
