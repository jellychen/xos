/**
 * @file box-tree.h
 * @brief Immutable array-based hierarchy for bounded primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_AABB_BOX_TREE_H
#define TS_BASE_MATH_SPATIAL_AABB_BOX_TREE_H

#include "bounds.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace XOS::TS::Detail {

/**
 * @brief Partitions primitive indices by binned surface area and keeps siblings adjacent.
 */
class BoxTree final {
    /**
     * @brief Node for spatial queries.
     */
    struct Node {
        /**
         * @brief Axis-aligned limits of the geometry.
         */
        Bounds bounds_;

        /**
         * @brief Offset of the left child or start of the leaf's primitive range.
         */
        std::uint32_t first_ = 0;

        /**
         * @brief Number of stored elements.
         */
        std::uint32_t count_ = 0;
    };

public:

    /**
     * @brief Partitions the supplied boxes into immutable search nodes.
     * @param boxes One finite axis-aligned box per primitive, borrowed during construction.
     * @throws std::length_error When child offsets cannot fit in the node index type.
     */
    void Build(std::span<const Bounds> boxes);

    /**
     * @brief Groups contiguous primitives and repartitions when the resulting boxes are loose.
     * @param boxes Finite bounds in face order, borrowed only during construction.
     * @throws std::length_error When child offsets cannot fit in the node index type.
     */
    void BuildForOverlap(std::span<const Bounds> boxes);

    /**
     * @brief Visits nearer children first and discards subtrees outside the current limit.
     * @param limit Current best score, tightened by the visitor.
     * @param score Lower bound for a node, with infinity indicating no intersection.
     * @param visit Receives an original primitive index, never an index into the sorted array.
     */
    template <class Score, class Visit>
    void Search(double& limit, Score&& score, Visit&& visit) const {
        if (nodes_.empty()) {
            return;
        }
        std::array<std::pair<double, std::uint32_t>, 64> pending;
        size_t                                           used = 0;
        pending[used++]                                       = {score(nodes_[0].bounds_), 0};
        while (used) {
            auto [lower, index] = pending[--used];
            if (!(lower <= limit) || !std::isfinite(lower)) {
                continue;
            }
            const auto& node = nodes_[index];
            if (node.count_) {
                for (auto i = node.first_; i < node.first_ + node.count_; ++i) {
                    visit(order_.empty() ? i : order_[i]);
                }
                continue;
            }
            auto   left = node.first_, right = left + 1;
            double a = score(nodes_[left].bounds_), b = score(nodes_[right].bounds_);
            if (a > b) {
                std::swap(a, b);
                std::swap(left, right);
            }
            if (b <= limit) {
                pending[used++] = {b, right};
            }
            if (a <= limit) {
                pending[used++] = {a, left};
            }
        }
    }

    /**
     * @brief Visits candidate primitives in leaves meeting the expanded query.
     * @param query Axis-aligned search volume.
     * @param padding Extra distance on each side in model units.
     * @param visit Receives original primitive indices, including possible false positives.
     */
    template <class Visit>
    void Overlap(const Bounds& query, double padding, Visit&& visit) const {
        if (nodes_.empty()) {
            return;
        }

        /*
         * All intersecting children have equal priority. Avoid computing
         * distances or ordering siblings in a boolean box query.
         */
        std::array<uint32_t, 64> pending;
        size_t                   used = 0;
        pending[used++]               = 0;
        while (used) {
            const auto& node = nodes_[pending[--used]];
            if (!node.bounds_.Overlaps(query, padding)) {
                continue;
            }
            if (node.count_) {
                for (auto i = node.first_; i < node.first_ + node.count_; ++i) {
                    visit(order_.empty() ? i : order_[i]);
                }
            } else {
                pending[used++] = node.first_ + 1;
                pending[used++] = node.first_;
            }
        }
    }

    /**
     * @brief Counts independent queries needed to enumerate all unordered overlapping pairs.
     * @return One query per ordered leaf or per primitive in a partitioned tree.
     */
    [[nodiscard]] size_t PairQueryCount() const noexcept {
        return order_.empty() ? (nodes_.size() + 1) / 2 : order_.size();
    }

    /**
     * @brief Enumerates a disjoint portion of the overlapping primitive pairs.
     * @param boxes Original primitive bounds used for construction.
     * @param query Index below PairQueryCount, each to be processed once.
     * @param visit Receives two distinct original indices in increasing order.
     */
    template <class Visit>
    void OverlapPairs(std::span<const Bounds> boxes, size_t query, Visit&& visit) const {
        if (!order_.empty()) {
            Overlap(boxes[query], 0, [&](uint32_t other) {
                if (query < other && boxes[query].Overlaps(boxes[other])) {
                    visit(static_cast<uint32_t>(query), other);
                }
            });
            return;
        }

        /*
         * Each pair of leaves has one lowest common ancestor. Only the leaf
         * in its left subtree visits the right subtree. The final level can
         * wrap in physical storage, so restore input order before the callback.
         */
        const auto  index = static_cast<uint32_t>(nodes_.size() / 2 + query);
        const auto& leaf  = nodes_[index];
        const auto  end   = leaf.first_ + leaf.count_;
        for (auto i = leaf.first_; i < end; ++i) {
            for (auto j = i + 1; j < end; ++j) {
                if (boxes[i].Overlaps(boxes[j])) {
                    visit(i, j);
                }
            }
        }

        /*
         * At most 29 sibling roots and 29 descendants can be pending for
         * the current four-primitive leaves and 31-bit primitive count.
         */
        std::array<uint32_t, 64> pending;
        size_t                   used = 0;
        for (auto i = index; i; i = (i - 1) / 2) {
            if (i & 1u) {
                pending[used++] = i + 1;
            }
        }
        while (used) {
            const auto& node = nodes_[pending[--used]];
            if (!leaf.bounds_.Overlaps(node.bounds_)) {
                continue;
            }
            if (!node.count_) {
                pending[used++] = node.first_ + 1;
                pending[used++] = node.first_;
                continue;
            }
            for (auto j = node.first_; j < node.first_ + node.count_; ++j) {
                for (auto i = leaf.first_; i < end; ++i) {
                    if (boxes[i].Overlaps(boxes[j])) {
                        visit(std::min(i, j), std::max(i, j));
                    }
                }
            }
        }
    }

private:

    /**
     * @brief Partitions the active primitive range into two child nodes.
     * @param boxes Boxes.
     * @param node Node.
     * @param begin Start of the range.
     * @param end End position or past-the-end index.
     * @param depth Depth in model units.
     */
    void Partition(
        std::span<const Bounds> boxes,
        std::uint32_t           node,
        std::uint32_t           begin,
        std::uint32_t           end,
        unsigned                depth);

    /**
     * @brief Nodes in storage order.
     */
    std::vector<Node> nodes_;

    /**
     * @brief Primitive permutation, empty for consecutive leaves.
     */
    std::vector<std::uint32_t> order_;
};
}

#endif
