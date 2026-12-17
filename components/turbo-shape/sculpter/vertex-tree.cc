/**
 * @file vertex-tree.cc
 * @brief Partitions sculpt vertices once and updates intersected bounds after each dab.
 */

#include "vertex-tree.h"

#include "spatial-order.h"

#include <algorithm>
#include <array>
#include <limits>

namespace XOS::TS::Sculpter::Detail {

namespace {

/**
 * @brief Caps the number of exact distance tests per intersected leaf.
 */
constexpr size_t kLeafSize = 48;

}

/**
 * @brief Builds the initial index without reordering the user's mesh.
 * @param mesh Nonempty surface with validated live slots.
 */
VertexTree::VertexTree(const Surface::Mesh& mesh) {
    order_ = SpatialOrder(mesh);
    nodes_.reserve(1 + 4 * order_->size() / kLeafSize);
    nodes_.push_back();
    Partition(mesh, 0, 0, order_->size());
}

/**
 * @brief Splits even coincident input points into two bounded, nonempty ranges.
 * @param mesh Initial coordinates.
 * @param node Destination node.
 * @param begin First index in the permutation.
 * @param end Exclusive end of the range.
 */
void VertexTree::Partition(const Surface::Mesh& mesh, size_t node, size_t begin, size_t end) {
    if (end - begin <= kLeafSize) {
        nodes_[node].first_ = begin;
        nodes_[node].count_ = end - begin;
        Update(mesh, node);
        return;
    }

    const size_t mid    = begin + (end - begin) / 2;
    const size_t first  = nodes_.size();
    nodes_[node].first_ = first;
    nodes_[node].count_ = 0;
    nodes_.resize(first + 2);
    Partition(mesh, first, begin, mid);
    Partition(mesh, first + 1, mid, end);
    Update(mesh, node);
}

/**
 * @brief Recomputes a single node without allocating or changing the partition.
 * @param mesh Current coordinates.
 * @param node Index of the node to refit.
 */
void VertexTree::Update(const Surface::Mesh& mesh, size_t node) {
    auto&        entry = nodes_[node];
    const size_t first = entry.first_;
    if (!entry.count_) {
        entry.lower_ = glm::min(nodes_.Ref(first).lower_, nodes_.Ref(first + 1).lower_);
        entry.upper_ = glm::max(nodes_.Ref(first).upper_, nodes_.Ref(first + 1).upper_);
        return;
    }

    /*
     * Initialize both bounds from real data so negative and very large positions are covered.
     */
    entry.lower_ = entry.upper_ = Position(mesh, (*order_)[first]);
    for (size_t i = first + 1; i < first + entry.count_; ++i) {
        const auto point = Position(mesh, (*order_)[i]);
        entry.lower_     = glm::min(entry.lower_, point);
        entry.upper_     = glm::max(entry.upper_, point);
    }
}

/**
 * @brief Visits the union of reflected spheres without duplicating overlap vertices.
 * @param mesh Geometry matching the active bounds.
 * @param centers Reflected centers in model coordinates.
 * @param radius Positive brush radius.
 * @param axes One unit axis per center for projected grabs, empty for spherical brushes.
 * @return Borrowed range of vertices strictly inside the footprint.
 */
std::span<const Surface::Vertex> VertexTree::Gather(
    const Surface::Mesh&        mesh,
    std::span<const glm::dvec3> centers,
    double                      radius,
    std::span<const glm::dvec3> axes) {
    hits_.clear();
    visited_.clear();

    /*
     * Median splits bound the pending sibling stack by the bit width of a vertex count.
     */
    std::array<size_t, std::numeric_limits<size_t>::digits + 1> stack;
    size_t                                                      remaining = 1;
    stack[0]                                                              = 0;
    const double squared                                                  = radius * radius;
    while (remaining) {
        const auto  index = stack[--remaining];
        const auto& node  = nodes_.Ref(index);
        /*
         * For a projected grab, test the infinite cylinder against a bounding sphere.
         * Exact point distances below remove conservative hits along the view direction.
         */
        bool intersects = false;
        for (size_t j = 0; j < centers.size() && !intersects; ++j) {
            if (axes.empty()) {
                const auto delta = centers[j] - glm::clamp(centers[j], node.lower_, node.upper_);
                intersects       = glm::dot(delta, delta) < squared;
            } else {
                const auto half   = (node.upper_ - node.lower_) * 0.5;
                const auto delta  = (node.lower_ - centers[j]) + half;
                const auto radial = delta - axes[j] * glm::dot(delta, axes[j]);
                const auto bound  = radius + glm::length(half);
                intersects        = glm::dot(radial, radial) <= bound * bound;
            }
        }
        if (!intersects) {
            continue;
        }
        visited_.push_back(index);
        if (!node.count_) {
            stack[remaining++] = node.first_ + 1;
            stack[remaining++] = node.first_;
            continue;
        }

        /*
         * Exact inclusion matters for seam vertices and very small brushes.
         */
        for (size_t i = node.first_; i < node.first_ + node.count_; ++i) {
            const auto point = Position(mesh, (*order_)[i]);
            for (size_t j = 0; j < centers.size(); ++j) {
                auto delta = point - centers[j];
                if (!axes.empty()) {
                    delta -= axes[j] * glm::dot(delta, axes[j]);
                }
                if (glm::dot(delta, delta) < squared) {
                    hits_.push_back((*order_)[i]);
                    break;
                }
            }
        }
    }
    return hits_;
}

/**
 * @brief Refits ancestors after all visited leaves have their final positions.
 * @param mesh Published deformation of the most recent query's input.
 */
void VertexTree::Refit(const Surface::Mesh& mesh) {
    for (auto it = visited_.rbegin(); it != visited_.rend(); ++it) {
        Update(mesh, *it);
    }
}

}
