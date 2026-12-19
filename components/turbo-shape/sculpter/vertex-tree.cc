/**
 * @file vertex-tree.cc
 * @brief Partitions sculpt vertices once and updates intersected bounds after each dab.
 */

#include "vertex-tree.h"

#include "spatial-order.h"

#include <algorithm>
#include <array>
#include <bit>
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
    original_slots_ = mesh.VerticesSize();
    order_          = SpatialOrder(mesh);

    /*
     * Midpoint selection needs both endpoints even for a coarse edge straddling a
     * small brush. Compute the bound once, then only widen it on edited patches.
     */
    for (auto face : mesh.Faces()) {
        longest_squared_ = std::max(longest_squared_, FaceExtentSquared(mesh, face));
    }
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
    nodes_[node].right_ = first + 1;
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
        entry.lower_ = glm::min(nodes_.Ref(first).lower_, nodes_.Ref(entry.right_).lower_);
        entry.upper_ = glm::max(nodes_.Ref(first).upper_, nodes_.Ref(entry.right_).upper_);
        return;
    }

    /*
     * Initialize both bounds from real data so negative and very large positions are covered.
     */
    entry.lower_ = entry.upper_ = Position(mesh, At(first));
    for (size_t i = first + 1; i < first + entry.count_; ++i) {
        const auto point = Position(mesh, At(i));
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
 * @param hits Exact candidates and containing copies.
 * @param visited Nodes intersecting the query, in parent-first order.
 */
void VertexTree::Gather(
    const Surface::Mesh&        mesh,
    std::span<const glm::dvec3> centers,
    double                      radius,
    std::span<const glm::dvec3> axes,
    std::vector<Candidate>&     hits,
    std::vector<size_t>&        visited) const {
    hits.clear();
    visited.clear();
    /*
     * Original and appended roots are traversed separately. A child can only
     * intersect copies that reached its parent, including at a symmetry seam.
     */
    const double squared  = radius * radius;
    const auto   all      = static_cast<std::uint8_t>((1u << centers.size()) - 1);
    const auto   traverse = [&](size_t root) {
        std::array<std::pair<size_t, std::uint8_t>, std::numeric_limits<size_t>::digits + 1> stack;
        size_t remaining   = 0;
        stack[remaining++] = {root, all};
        while (remaining) {
            const auto [index, candidates] = stack[--remaining];
            const auto&  node              = nodes_.Ref(index);
            std::uint8_t active            = 0;
            for (unsigned bits = candidates; bits; bits &= bits - 1) {
                const auto j = std::countr_zero(bits);
                if (axes.empty()) {
                    const auto delta =
                        centers[j] - glm::clamp(centers[j], node.lower_, node.upper_);
                    if (glm::dot(delta, delta) < squared) {
                        active |= 1u << j;
                    }
                } else {
                    const auto half   = (node.upper_ - node.lower_) * 0.5;
                    const auto delta  = (node.lower_ - centers[j]) + half;
                    const auto radial = delta - axes[j] * glm::dot(delta, axes[j]);
                    const auto bound  = radius + glm::length(half);
                    if (glm::dot(radial, radial) <= bound * bound) {
                        active |= 1u << j;
                    }
                }
            }
            if (!active) {
                continue;
            }
            visited.push_back(index);
            if (!node.count_) {
                stack[remaining++] = {node.right_, active};
                stack[remaining++] = {node.first_, active};
                continue;
            }

            /*
             * Keep all overlapping copies for pressure normalization but store one hit.
             */
            for (size_t i = node.first_; i < node.first_ + node.count_; ++i) {
                const auto   vertex = At(i);
                const auto   point  = Position(mesh, vertex);
                std::uint8_t mask   = 0;
                for (unsigned bits = active; bits; bits &= bits - 1) {
                    const auto j     = std::countr_zero(bits);
                    auto       delta = point - centers[j];
                    if (!axes.empty()) {
                        delta -= axes[j] * glm::dot(delta, axes[j]);
                    }
                    if (glm::dot(delta, delta) < squared) {
                        mask |= 1u << j;
                    }
                }
                if (mask) {
                    hits.emplace_back(vertex, mask);
                }
            }
        }
    };
    traverse(0);
    for (auto it = extra_roots_.rbegin(); it != extra_roots_.rend(); ++it) {
        if (*it) {
            traverse(*it);
        }
    }
}

/**
 * @brief Refits ancestors after all visited leaves have their final positions.
 * @param mesh Version receiving the deformation.
 * @param visited Parent-first traversal of the accepted patch.
 * @param longestSquared Local maximum squared side length.
 */
void VertexTree::Refit(
    const Surface::Mesh&    mesh,
    std::span<const size_t> visited,
    double                  longestSquared) {
    longest_squared_ = std::max(longest_squared_, longestSquared);
    for (auto it = visited.rbegin(); it != visited.rend(); ++it) {
        Update(mesh, *it);
    }
}

/**
 * @brief Links complete appended subtrees like the carries of a binary counter.
 * @param mesh Append-only refinement of the indexed mesh.
 * @param first First newly allocated vertex slot.
 * @param longestSquared Local maximum squared side length.
 */
void VertexTree::Append(const Surface::Mesh& mesh, size_t first, double longestSquared) {
    longest_squared_ = std::max(longest_squared_, longestSquared);
    while (first < mesh.VerticesSize()) {
        const size_t count = std::min(kLeafSize, mesh.VerticesSize() - first);
        size_t       root  = nodes_.size();
        nodes_.push_back();
        nodes_[root].first_ = order_->size() + (first - original_slots_);
        nodes_[root].count_ = count;
        Update(mesh, root);
        first += count;

        /*
         * Only newly created ancestors change. Retained snapshots keep the old
         * roots and untouched pages, even if later strokes take another branch.
         */
        size_t level = 0;
        while (level < extra_roots_.size() && extra_roots_[level]) {
            const size_t parent = nodes_.size();
            nodes_.push_back();
            nodes_[parent].first_ = extra_roots_[level];
            nodes_[parent].right_ = root;
            Update(mesh, parent);
            root                  = parent;
            extra_roots_[level++] = 0;
        }
        if (level == extra_roots_.size()) {
            extra_roots_.push_back(root);
        } else {
            extra_roots_[level] = root;
        }
    }
}

}
