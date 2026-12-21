/**
 * @file lazy.cc
 * @brief Shares immutable range bounds while expanding only nodes entered by a ray.
 */

#include "lazy.h"

#include "parallel.h"

#include <algorithm>
#include <bit>

#include <glm/common.hpp>

#if defined(__ARM_NEON) && defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

namespace XOS::TS::Detail {
namespace {

/**
 * @brief Number of faces summarized together before the first traversal.
 */
constexpr std::size_t kRange = 256;

/**
 * @brief Reduces a consecutive run of faces without constructing its descendants.
 * @param geometry Packed positions in shared or expanded layout.
 * @param begin First included face in traversal order.
 * @param end Exclusive face limit, strictly greater than begin.
 * @param low Receives the XYZ minima of every corner in the run.
 * @param high Receives the corresponding maxima.
 */
void BoundFaces(
    const Geometry& geometry,
    std::size_t     begin,
    std::size_t     end,
    glm::vec3&      low,
    glm::vec3&      high) noexcept {
    /*
     * Both representations expose a sequence of corners. Load XY and YZ as
     * overlapping pairs, including at the last vertex of the owned array.
     */
    const auto corner = [&](std::size_t i) noexcept {
        const auto* xyz = geometry.vertices_
                              ? geometry.vertices_ + 3 * std::size_t(geometry.faces_[i])
                              : geometry.faces_ + 3 * i;
#if defined(__ARM_NEON) && defined(__aarch64__)
        return vreinterpretq_f32_u32(vcombine_u32(vld1_u32(xyz), vld1_u32(xyz + 1)));
#elif defined(__SSE2__) || defined(_M_X64)
        const auto p = Geometry::Position(xyz);
        return _mm_set_ps(p.z, p.y, p.y, p.x);
#else
        return Geometry::Position(xyz);
#endif
    };
    /*
     * Accumulate each triangle's three corners independently to avoid a long
     * chain of dependent minima and maxima over an entire coarse range.
     */
    auto minA = corner(3 * begin);
    auto minB = corner(3 * begin + 1);
    auto minC = corner(3 * begin + 2);
    auto maxA = minA;
    auto maxB = minB;
    auto maxC = minC;
#if defined(__ARM_NEON) && defined(__aarch64__)
    const auto smaller = [](auto a, auto b) noexcept { return vminq_f32(a, b); };
    const auto larger  = [](auto a, auto b) noexcept { return vmaxq_f32(a, b); };
#elif defined(__SSE2__) || defined(_M_X64)
    const auto smaller = [](auto a, auto b) noexcept { return _mm_min_ps(a, b); };
    const auto larger  = [](auto a, auto b) noexcept { return _mm_max_ps(a, b); };
#else
    const auto smaller = [](auto a, auto b) noexcept { return glm::min(a, b); };
    const auto larger  = [](auto a, auto b) noexcept { return glm::max(a, b); };
#endif
    for (auto i = begin + 1; i < end; ++i) {
        const auto a = corner(3 * i);
        const auto b = corner(3 * i + 1);
        const auto c = corner(3 * i + 2);
        minA         = smaller(minA, a);
        minB         = smaller(minB, b);
        minC         = smaller(minC, c);
        maxA         = larger(maxA, a);
        maxB         = larger(maxB, b);
        maxC         = larger(maxC, c);
    }
    const auto minimum = smaller(minA, smaller(minB, minC));
    const auto maximum = larger(maxA, larger(maxB, maxC));
#if defined(__ARM_NEON) && defined(__aarch64__)
    low  = {vgetq_lane_f32(minimum, 0), vgetq_lane_f32(minimum, 1), vgetq_lane_f32(minimum, 3)};
    high = {vgetq_lane_f32(maximum, 0), vgetq_lane_f32(maximum, 1), vgetq_lane_f32(maximum, 3)};
#elif defined(__SSE2__) || defined(_M_X64)
    float a[4], b[4];
    _mm_storeu_ps(a, minimum);
    _mm_storeu_ps(b, maximum);
    low  = {a[0], a[1], a[3]};
    high = {b[0], b[1], b[3]};
#else
    low  = minimum;
    high = maximum;
#endif
}

/**
 * @brief Reduces cached bounds for a large child without visiting its nodes.
 * @param nodes Node array with six immutable summary floats in selected records.
 * @param begin First included face, aligned to a summary boundary.
 * @param end Exclusive face limit, possibly at a partial final range.
 * @param low Receives the child minima.
 * @param high Receives the child maxima.
 */
void BoundRanges(
    const OcclusionNode* nodes,
    std::size_t          begin,
    std::size_t          end,
    glm::vec3&           low,
    glm::vec3&           high) noexcept {
    /*
     * Summaries occupy separate fields from the mutable traversal payload.
     * Readers can safely reduce them while another branch expands in place.
     */
    const auto first = begin / kRange;
    const auto last  = 1 + (end - 1) / kRange;
    for (int axis = 0; axis < 3; ++axis) {
        low[axis]  = nodes[first].range_low_[axis];
        high[axis] = nodes[first].range_high_[axis];
    }
    for (auto i = first + 1; i < last; ++i) {
        for (int axis = 0; axis < 3; ++axis) {
            low[axis]  = std::min(low[axis], nodes[i].range_low_[axis]);
            high[axis] = std::max(high[axis], nodes[i].range_high_[axis]);
        }
    }
}

}

/**
 * @brief Prepares range summaries in the unused tail of existing records.
 * @param nodes Reserved hierarchy storage.
 * @param root Last active node offset.
 * @param geometry Immutable snapshot in final face order.
 * @param count Number of retained triangles.
 * @param parallel Allow parallel range reduction for large meshes.
 */
void PrepareRoot(
    OcclusionNode*  nodes,
    std::uint32_t   root,
    const Geometry& geometry,
    std::uint32_t   count,
    bool            parallel) noexcept {
    /*
     * A bottom node covers sixteen faces. Every level multiplies coverage by
     * four. No descendant record needs a state byte until its parent is visited.
     */
    auto& node   = nodes[root];
    node.first_  = 0;
    node.state_  = kPendingNode;
    node.height_ = static_cast<std::uint8_t>((std::bit_width((count - 1) / 16) + 1) / 2);
    if (count <= kRange) {
        return;
    }

    /*
     * Jobs operate on adjacent summaries to amortize scheduling. The retained
     * geometry and summary storage are disjoint even for a partial final chunk.
     */
    constexpr std::size_t kChunk = 16;
    const auto            ranges = 1 + (count - 1) / kRange;
    RunOcclusionJobs<true>(1 + (ranges - 1) / kChunk, parallel, [&](std::size_t job) noexcept {
        const auto end = std::min((job + 1) * kChunk, ranges);
        for (auto i = job * kChunk; i < end; ++i) {
            glm::vec3 low, high;
            BoundFaces(
                geometry, i * kRange, std::min((i + 1) * kRange, std::size_t(count)), low, high);
            for (int axis = 0; axis < 3; ++axis) {
                nodes[i].range_low_[axis]  = low[axis];
                nodes[i].range_high_[axis] = high[axis];
            }
        }
    });
}

/**
 * @brief Claims one node and initializes only its immediate child descriptors.
 * @param nodes Bottom-up level storage with one pending or busy node.
 * @param index Node reached by a query.
 * @param geometry Owned positions and lazy build counter.
 * @param count Number of active triangles.
 */
void ExpandNode(
    OcclusionNode*  nodes,
    std::uint32_t   index,
    const Geometry& geometry,
    std::uint32_t   count) noexcept {
    auto&           node = nodes[index];
    std::atomic_ref state(node.state_);
    auto            expected = kPendingNode;
    if (!state.compare_exchange_strong(expected, kBuildingNode, std::memory_order_acq_rel)) {
        /*
         * Mark contention before sleeping. A completed exchange either prevents
         * this transition or observes the waiting bit and wakes all readers.
         */
        if (expected == kBuildingNode &&
            state.compare_exchange_strong(expected, kWaitingNode, std::memory_order_acq_rel)) {
            expected = kWaitingNode;
        }
        if (expected == kWaitingNode) {
            state.wait(kWaitingNode, std::memory_order_acquire);
        }
        return;
    }

    /*
     * The node address and its first face determine the base of the child
     * level. Use a wide intermediate so the largest root can cover 2^32 faces.
     */
    const std::size_t first = node.first_;
    const std::size_t width = std::size_t(4) << (2 * node.height_);
    const auto        lanes = std::min<std::size_t>(4, 1 + (count - first - 1) / width);
    node.mask_              = static_cast<std::uint8_t>((1u << lanes) - 1);
    node.leaves_            = node.height_ == 0;
    if (!node.leaves_) {
        const auto position = first / (4 * width);
        const auto below    = 1 + (count - 1) / width;
        node.first_         = static_cast<std::uint32_t>(index - position - below + 4 * position);
    }

    /*
     * The parent needs only four conservative boxes. Unvisited children get
     * range descriptors, never their own boxes, masks or grandchild pointers.
     */
    glm::vec3 low, high;
    for (unsigned lane = 0; lane < 4; ++lane) {
        if (lane < lanes) {
            const auto begin = first + lane * width;
            const auto end   = std::min(begin + width, std::size_t(count));
            if (width >= kRange) {
                BoundRanges(nodes, begin, end, low, high);
            } else {
                BoundFaces(geometry, begin, end, low, high);
            }
            if (!node.leaves_) {
                auto& child   = nodes[node.first_ + lane];
                child.first_  = static_cast<std::uint32_t>(begin);
                child.height_ = node.height_ - 1;
                child.state_  = kPendingNode;
            }
        }
        for (int axis = 0; axis < 3; ++axis) {
            node.low_[axis][lane]  = low[axis];
            node.high_[axis][lane] = high[axis];
        }
    }
    geometry.built_->fetch_add(1, std::memory_order_relaxed);
    if (state.exchange(kReadyNode, std::memory_order_release) == kWaitingNode) {
        state.notify_all();
    }
}

}
