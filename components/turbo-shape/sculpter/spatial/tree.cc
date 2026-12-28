/**
 * @file tree.cc
 * @brief Partitions sculpt vertices once and updates intersected bounds after each dab.
 */

#include "tree.h"

#include "order.h"
#include "sculpter/stroke/batch.h"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>

namespace XOS::TS::Sculpter::Detail {

namespace {

/**
 * @brief Caps the number of exact distance tests per intersected leaf.
 */
constexpr size_t kLeafSize = 192;

}

/**
 * @brief Builds the initial index without reordering the user's mesh.
 * @param mesh Nonempty surface with validated live slots.
 */
VertexTree::VertexTree(const SculptMesh& mesh) {
    rings_          = mesh.rings_;
    original_slots_ = mesh.VerticesSize();
    order_          = SpatialOrder(mesh);

    /*
     * Midpoint selection needs both endpoints even for a coarse edge straddling a
     * small brush. Compute the bound once, then only widen it on edited patches.
     */
    constexpr size_t    kRange = 2048;
    std::vector<double> maxima((mesh.FacesSize() + kRange - 1) / kRange);
    SculptFor(maxima.size(), 1, [&](size_t block) {
        const auto limit = std::min<size_t>(mesh.FacesSize(), (block + 1) * kRange);
        double     bound = 0.;
        for (size_t i = block * kRange; i < limit; ++i) {
            const Surface::Face face(static_cast<Surface::IndexType>(i));
            if (!mesh.IsDeleted(face)) {
                bound = std::max(bound, FaceExtentSquared(mesh, face));
            }
        }
        maxima[block] = bound;
    });
    for (double bound : maxima) {
        longest_squared_ = std::max(longest_squared_, bound);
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
void VertexTree::Partition(const SculptMesh& mesh, size_t node, size_t begin, size_t end) {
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
void VertexTree::Update(const SculptMesh& mesh, size_t node) {
    auto&        entry = nodes_[node];
    const size_t first = entry.first_;
    if (!entry.count_) {
        entry.lower_ = glm::min(nodes_.Ref(first).lower_, nodes_.Ref(entry.right_).lower_);
        entry.upper_ = glm::max(nodes_.Ref(first).upper_, nodes_.Ref(entry.right_).upper_);
        return;
    }

    UpdateLeaf(mesh, entry);
}

/**
 * @brief Initialize both limits from a real vertex, including negative coordinates.
 * @param mesh Geometry matching the permutation.
 * @param entry Detached leaf in the working version.
 */
void VertexTree::UpdateLeaf(const SculptMesh& mesh, Node& entry) const {
    const auto first = entry.first_;
    entry.lower_ = entry.upper_ = Position(mesh, At(first));
    for (size_t i = first + 1; i < first + entry.count_; ++i) {
        const auto point = Position(mesh, At(i));
        entry.lower_     = glm::min(entry.lower_, point);
        entry.upper_     = glm::max(entry.upper_, point);
    }
}

/**
 * @brief Find a reflected seed without materializing or scanning the full footprint.
 * @param mesh Frozen positions associated with the indexed bounds.
 * @param center Reflected sample position in model space.
 * @param radius Strict sphere radius in model units.
 * @return Same seed as the ordered gather, or an invalid vertex for an empty query.
 */
Surface::Vertex VertexTree::Nearest(const SculptMesh& mesh, const glm::dvec3& center, double radius)
    const {
    if (!extra_roots_.empty() || !order_ || order_->empty()) {
        return {};
    }

    /*
     * Visit the closer child first to tighten the radius early. A lower spatial
     * slot wins equal distances, just as in the left-to-right full gather.
     */
    const auto lowerBound = [&](size_t index) {
        const auto& node  = nodes_.Ref(index);
        const auto  delta = center - glm::clamp(center, node.lower_, node.upper_);
        return glm::dot(delta, delta);
    };
    const double limit = radius * radius;
    double       best  = limit;
    size_t       slot  = order_->size();
    const auto   visit = [&](const auto& self, size_t index, double lower) -> void {
        if (lower > best || !(lower < limit)) {
            return;
        }
        const auto& node = nodes_.Ref(index);
        if (!node.count_) {
            const auto left  = lowerBound(node.first_);
            const auto right = lowerBound(node.right_);
            if (left <= right) {
                self(self, node.first_, left);
                self(self, node.right_, right);
            } else {
                self(self, node.right_, right);
                self(self, node.first_, left);
            }
            return;
        }

        /*
         * Use the same strict boundary and squared metric as the candidate mask.
         */
        for (size_t i = node.first_; i < node.first_ + node.count_; ++i) {
            const auto delta = Position(mesh, At(i)) - center;
            const auto d2    = glm::dot(delta, delta);
            if (d2 < best || (d2 == best && d2 < limit && i < slot)) {
                slot = i;
                best = d2;
            }
        }
    };
    visit(visit, 0, lowerBound(0));
    return slot == order_->size() ? Surface::Vertex{} : At(slot);
}

/**
 * @brief Traverse the union once so overlapping mirrors share a single writer.
 * @param centers Model-space sphere centers in reflection order.
 * @param radius Sphere radius in model units.
 * @param blockSize Width of an aligned block in the spatial permutation.
 * @param limit Maximum conservative slot count.
 * @param ranges Receives one interval per occupied block.
 * @param visited Receives affected nodes for the candidate bounds update.
 * @return Slot count, or zero to request the ordinary gather.
 */
size_t VertexTree::GatherBlocks(
    std::span<const glm::dvec3> centers,
    double                      radius,
    size_t                      blockSize,
    size_t                      limit,
    std::vector<Range>&         ranges,
    std::vector<size_t>&        visited) const {
    ranges.clear();
    visited.clear();
    if (!extra_roots_.empty() || !blockSize || centers.empty() || centers.size() > 8) {
        return 0;
    }
    const double                                                squared = radius * radius;
    size_t                                                      count   = 0;
    std::array<size_t, std::numeric_limits<size_t>::digits + 1> stack{};
    size_t                                                      remaining = 1;
    while (remaining) {
        const auto  index      = stack[--remaining];
        const auto& node       = nodes_.Ref(index);
        const auto  intersects = [&](const glm::dvec3& center) {
            const auto delta = center - glm::clamp(center, node.lower_, node.upper_);
            return glm::dot(delta, delta) < squared;
        };
        if (std::none_of(centers.begin(), centers.end(), intersects)) {
            continue;
        }
        visited.push_back(index);
        if (!node.count_) {
            stack[remaining++] = node.right_;
            stack[remaining++] = node.first_;
            continue;
        }
        /*
         * Retain the leaf tests for the reflected kernel. A single tip uses
         * its own distance directly for the area normal, so skip this work.
         */
        std::uint8_t candidates = 1, inside = 0;
        if (centers.size() > 1) {
            candidates = 0;
            for (size_t i = 0; i < centers.size(); ++i) {
                const auto& c = centers[i];
                if (!intersects(c)) {
                    continue;
                }
                candidates |= 1u << i;
                const auto far = glm::max(glm::abs(c - node.lower_), glm::abs(c - node.upper_));
                if (glm::dot(far, far) < squared) {
                    inside |= 1u << i;
                }
            }
        }
        const auto end = node.first_ + node.count_;
        for (size_t first = node.first_; first < end;) {
            const auto block = first / blockSize;
            const auto last  = std::min(end, (block + 1) * blockSize);
            if (ranges.empty() || ranges.back().first_ / blockSize != block) {
                ranges.push_back({first, last, candidates, inside});
                count += last - first;
            } else {
                auto& range = ranges.back();
                count += last - range.end_;
                range.candidates_ |= candidates;
                range.inside_ = range.end_ == first ? range.inside_ & inside : 0;
                range.end_    = last;
            }
            if (count > limit) {
                return 0;
            }
            first = last;
        }
    }
    return count;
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
    const SculptMesh&           mesh,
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

            // A fully covered leaf can emit its contiguous range without
            // reading a single position. Partial or overlapping tips still
            // use exact point tests and the same strict boundary.
            if (axes.empty() && std::has_single_bit(active)) {
                const auto& c   = centers[std::countr_zero(active)];
                const auto  far = glm::max(glm::abs(c - node.lower_), glm::abs(c - node.upper_));
                if (glm::dot(far, far) < squared) {
                    const size_t offset = hits.size();
                    hits.resize(offset + node.count_);
                    for (size_t i = 0; i < node.count_; ++i) {
                        hits[offset + i] = {At(node.first_ + i), active};
                    }
                    continue;
                }
                for (size_t i = node.first_; i < node.first_ + node.count_; ++i) {
                    const auto vertex = At(i);
                    const auto delta  = Position(mesh, vertex) - c;
                    if (glm::dot(delta, delta) < squared) {
                        hits.emplace_back(vertex, active);
                    }
                }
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
    const SculptMesh&       mesh,
    std::span<const size_t> visited,
    double                  longestSquared) {
    longest_squared_ = std::max(longest_squared_, longestSquared);
    if (visited.size() < 512) {
        for (auto it = visited.rbegin(); it != visited.rend(); ++it) {
            Update(mesh, *it);
        }
        return;
    }
    // Gather visits each leaf once. Detach COW pages before any worker
    // starts, then propagate the completed bounds up the tree in order.
    std::vector<Node*> leaves;
    leaves.reserve(visited.size() / 2 + 1);
    for (size_t i : visited) {
        if (nodes_.Ref(i).count_) {
            leaves.push_back(&nodes_[i]);
        }
    }
    SculptFor(leaves.size(), 32, [&](size_t i) { UpdateLeaf(mesh, *leaves[i]); });
    for (auto it = visited.rbegin(); it != visited.rend(); ++it) {
        if (!nodes_.Ref(*it).count_) {
            Update(mesh, *it);
        }
    }
}

/**
 * @brief Links complete appended subtrees like the carries of a binary counter.
 * @param mesh Append-only refinement of the indexed mesh.
 * @param first First newly allocated vertex slot.
 * @param longestSquared Local maximum squared side length.
 */
void VertexTree::Append(const SculptMesh& mesh, size_t first, double longestSquared) {
    longest_squared_ = std::max(longest_squared_, longestSquared);
    rings_           = mesh.rings_;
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
