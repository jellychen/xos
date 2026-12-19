/**
 * @file box-tree.cc
 * @brief Builds surface-area partitions without allocating per-node primitive lists.
 */

#include "box-tree.h"

#include <algorithm>
#include <numeric>
#include <stdexcept>

namespace XOS::TS::Detail {

/**
 * @brief Builds the box tree from the current inputs.
 * @param boxes One finite axis-aligned box per primitive, borrowed during construction.
 * @throws std::length_error Too many BVH primitives.
 */
void BoxTree::Build(std::span<const Bounds> boxes) {
    if (boxes.size() > std::numeric_limits<std::uint32_t>::max() / 2) {
        throw std::length_error("Too many BVH primitives");
    }
    nodes_.clear();
    order_.resize(boxes.size());
    if (boxes.empty()) {
        return;
    }
    std::iota(order_.begin(), order_.end(), 0u);
    nodes_.reserve(boxes.size() / 2 + 1);
    nodes_.emplace_back();
    Partition(boxes, 0, 0, static_cast<std::uint32_t>(boxes.size()), 0);
}

/**
 * @brief Builds a compact bottom-up tree when primitive order already has spatial locality.
 * @param boxes Finite bounds in the original primitive order.
 * @throws std::length_error When child offsets cannot fit in the node index type.
 */
void BoxTree::BuildForOverlap(std::span<const Bounds> boxes) {
    constexpr uint32_t kLeafSize = 4;
    if (boxes.size() <= kLeafSize || boxes.size() > std::numeric_limits<uint32_t>::max() / 2) {
        Build(boxes);
        return;
    }

    /*
     * Put the leaves in the last consecutive slots of a complete binary tree.
     * Siblings remain adjacent even when the leaf count is not a power of two.
     */
    const auto count  = static_cast<uint32_t>(boxes.size());
    const auto leaves = (count + kLeafSize - 1) / kLeafSize;
    nodes_.clear();
    nodes_.resize(2 * leaves - 1);
    double primitiveArea = 0, nodeArea = 0;
    for (uint32_t i = 0; i < leaves; ++i) {
        auto& node  = nodes_[leaves - 1 + i];
        node.first_ = i * kLeafSize;
        node.count_ = std::min(kLeafSize, count - node.first_);
        for (uint32_t j = node.first_; j < node.first_ + node.count_; ++j) {
            node.bounds_.Extend(boxes[j]);
            primitiveArea += boxes[j].HalfArea();
        }
        nodeArea += node.bounds_.HalfArea();
    }
    for (uint32_t i = leaves - 1; i > 0; --i) {
        auto& node   = nodes_[i - 1];
        node.first_  = 2 * i - 1;
        node.bounds_ = nodes_[node.first_].bounds_;
        node.bounds_.Extend(nodes_[node.first_ + 1].bounds_);
        nodeArea += node.bounds_.HalfArea();
    }

    /*
     * A scattered import can make an ordered tree visit nearly every leaf.
     * This limit only selects a construction strategy. Both paths visit every
     * potentially overlapping primitive and use the same narrow phase.
     */
    constexpr double kAreaBudget = 128;
    const auto       affordable  = [&] {
        if (!(primitiveArea > 0) || !(nodeArea <= 4 * kAreaBudget * primitiveArea)) {
            return false;
        }
        if (nodeArea <= kAreaBudget * primitiveArea) {
            return true;
        }

        /*
         * Long grid rows can inflate upper-level area without increasing
         * the number of tested leaves. Sample complete leaf queries before
         * paying for a spatial rebuild. Stop on excessive work.
         */
        constexpr uint32_t kSamples = 64;
        constexpr uint32_t kVisits  = 512;
        uint32_t           budget   = kSamples * kVisits;
        for (uint32_t i = 0; i < kSamples; ++i) {
            const auto index =
                static_cast<uint32_t>((uint64_t(2 * i + 1) * leaves) / (2 * kSamples));
            const auto&              query = nodes_[leaves - 1 + index].bounds_;
            std::array<uint32_t, 32> pending;
            size_t                   used = 0;
            pending[used++]               = 0;
            while (used) {
                if (!budget--) {
                    return false;
                }
                const auto& node = nodes_[pending[--used]];
                if (!node.count_ && node.bounds_.Overlaps(query)) {
                    pending[used++] = node.first_;
                    pending[used++] = node.first_ + 1;
                }
            }
        }
        return true;
    };
    if (!affordable()) {
        Build(boxes);
        return;
    }

    /*
     * The complete tree indexes consecutive primitives directly. An empty
     * permutation identifies this layout for the pair traversal.
     */
    order_.clear();
}

/**
 * @brief Partitions the active primitive range into two child nodes.
 * @param boxes Boxes.
 * @param node Node.
 * @param begin Start of the range.
 * @param end End position or past-the-end index.
 * @param depth Depth in model units.
 */
void BoxTree::Partition(
    std::span<const Bounds> boxes,
    std::uint32_t           node,
    std::uint32_t           begin,
    std::uint32_t           end,
    unsigned                depth) {
    /*
     * Bins.
     */
    constexpr unsigned kBins = 12;
    const auto         count = end - begin;
    Bounds             bounds, centers;
    for (auto i = begin; i != end; ++i) {
        const auto& b = boxes[order_[i]];
        bounds.Extend(b);
        centers.Extend(b.low_ + b.high_);
    }
    nodes_[node] = {bounds, begin, count};
    if (count <= 4 || depth >= 60) {
        return;
    }
    const auto extent = centers.high_ - centers.low_;
    int        axis   = extent.x >= extent.y ? 0 : 1;
    if (extent.z > extent[axis]) {
        axis = 2;
    }
    if (!(extent[axis] > 0) || !std::isfinite(extent[axis])) {
        return;
    }

    const double scale = kBins / extent[axis];
    if (!std::isfinite(scale)) {
        return;
    }
    auto bucket = [&](unsigned index) {
        const auto& b = boxes[index];
        return std::min(
            kBins - 1,
            static_cast<unsigned>((b.low_[axis] + b.high_[axis] - centers.low_[axis]) * scale));
    };
    std::array<Bounds, kBins>   bins;
    std::array<unsigned, kBins> sizes{};
    for (auto i = begin; i != end; ++i) {
        const auto bin = bucket(order_[i]);
        bins[bin].Extend(boxes[order_[i]]);
        ++sizes[bin];
    }

    /*
     * Combine prefix and suffix areas once per bin. An empty side is never selected.
     */
    std::array<double, kBins> costs{};
    Bounds                    left, right;
    unsigned                  acc = 0;
    for (unsigned i = 0; i < kBins - 1; ++i) {
        left.Extend(bins[i]);
        acc += sizes[i];
        costs[i] = acc ? left.HalfArea() * acc : std::numeric_limits<double>::infinity();
    }
    unsigned split = 0;
    double   best  = std::numeric_limits<double>::infinity();
    acc            = 0;
    for (unsigned i = kBins - 1; i > 0; --i) {
        right.Extend(bins[i]);
        acc += sizes[i];
        if (!acc) {
            continue;
        }
        const double cost = costs[i - 1] + right.HalfArea() * acc;
        if (cost < best) {
            best  = cost;
            split = i;
        }
    }
    if (!split || (count <= 12 && best >= bounds.HalfArea() * count)) {
        return;
    }
    auto pivot     = std::partition(order_.begin() + begin, order_.begin() + end, [&](unsigned id) {
        return bucket(id) < split;
    });
    const auto mid = static_cast<std::uint32_t>(pivot - order_.begin());
    if (mid == begin || mid == end) {
        return;
    }
    auto child   = static_cast<std::uint32_t>(nodes_.size());
    nodes_[node] = {bounds, child, 0};
    nodes_.resize(child + 2);
    Partition(boxes, child, begin, mid, depth + 1);
    Partition(boxes, child + 1, mid, end, depth + 1);
}
}
