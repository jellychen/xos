/**
 * @file bounds.h
 * @brief SIMD construction of four-triangle bounds and four-sibling reductions.
 */

#ifndef TS_OCCLUSION_BOUNDS_H
#define TS_OCCLUSION_BOUNDS_H

#include "node.h"
#include "triangle-input.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(__ARM_NEON) && defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

namespace XOS::TS::Detail {

#if (defined(__ARM_NEON) && defined(__aarch64__)) || defined(__SSE2__) || defined(_M_X64)

/**
 * @brief Computes four complete leaf bounds with XYZ reductions in parallel.
 * @tparam Permuted Gather faces by their original ordinals when true.
 * @param mesh Validated source vertices and triangle triples.
 * @param first First of sixteen consecutive destination faces.
 * @param data Output ordinals and index triples. Input order is copied in bulk by the caller.
 * @param node Destination for four bounds. The caller sets the active mask and child offset.
 */
template <bool Permuted>
inline void BoundIndexedGroup(
    const TriangleInput& mesh,
    std::size_t          first,
    std::uint32_t*       data,
    OcclusionNode&       node) noexcept {
    /*
     * The two overlapping XY and YZ loads are safe even for the final packed vertex.
     * Lanes zero, one and three carry XYZ. Duplicating Y needs no extra input padding.
     */
    const auto load = [&](std::size_t index) noexcept {
#if defined(__ARM_NEON) && defined(__aarch64__)
        const auto* xyz = static_cast<const std::byte*>(mesh.vertices_) + 3 * index * sizeof(float);
        float32x2_t xy, yz;
        std::memcpy(&xy, xyz, sizeof(xy));
        std::memcpy(&yz, xyz + sizeof(float), sizeof(yz));
        return vcombine_f32(xy, yz);
#else
        const auto xyz = mesh.Vertex(index);
        return _mm_set_ps(xyz.z, xyz.y, xyz.y, xyz.x);
#endif
    };

    /*
     * Reduce the three corners independently before accumulating all four faces.
     * A fixed trip count lets the compiler interleave gathers with SIMD operations.
     */
    for (unsigned lane = 0; lane < 4; ++lane) {
        const auto start = first + 4 * lane;
#if defined(__ARM_NEON) && defined(__aarch64__)
        float32x4_t low, high;
#else
        __m128 low, high;
#endif
        for (unsigned offset = 0; offset < 4; ++offset) {
            const auto  i    = start + offset;
            const auto  id   = Permuted ? data[i] : i;
            const auto* face = mesh.indices_ + 3 * id;
            if constexpr (Permuted) {
                std::memcpy(data + mesh.count_ + 3 * i, face, 3 * sizeof(std::uint32_t));
            }
            const auto a = load(face[0]);
            const auto b = load(face[1]);
            const auto c = load(face[2]);
#if defined(__ARM_NEON) && defined(__aarch64__)
            const auto minimum = vminq_f32(a, vminq_f32(b, c));
            const auto maximum = vmaxq_f32(a, vmaxq_f32(b, c));
            low                = offset ? vminq_f32(low, minimum) : minimum;
            high               = offset ? vmaxq_f32(high, maximum) : maximum;
#else
            const auto minimum = _mm_min_ps(a, _mm_min_ps(b, c));
            const auto maximum = _mm_max_ps(a, _mm_max_ps(b, c));
            low                = offset ? _mm_min_ps(low, minimum) : minimum;
            high               = offset ? _mm_max_ps(high, maximum) : maximum;
#endif
        }

        /*
         * Scatter only the three distinct coordinates to the node's axis arrays.
         */
#if defined(__ARM_NEON) && defined(__aarch64__)
        node.low_[0][lane]  = vgetq_lane_f32(low, 0);
        node.low_[1][lane]  = vgetq_lane_f32(low, 1);
        node.low_[2][lane]  = vgetq_lane_f32(low, 3);
        node.high_[0][lane] = vgetq_lane_f32(high, 0);
        node.high_[1][lane] = vgetq_lane_f32(high, 1);
        node.high_[2][lane] = vgetq_lane_f32(high, 3);
#else
        float minima[4], maxima[4];
        _mm_storeu_ps(minima, low);
        _mm_storeu_ps(maxima, high);
        node.low_[0][lane]  = minima[0];
        node.low_[1][lane]  = minima[1];
        node.low_[2][lane]  = minima[3];
        node.high_[0][lane] = maxima[0];
        node.high_[1][lane] = maxima[1];
        node.high_[2][lane] = maxima[3];
#endif
    }
}

#endif

/**
 * @brief Combines four sibling records into the three axis arrays of a parent.
 * @param nodes Preceding level including fully initialized padding lanes.
 * @param first Absolute offset of the first child.
 * @param limit Exclusive end of the child level.
 * @param parent Writable parent with child addresses already assigned.
 */
inline void MergeBounds(
    const OcclusionNode* nodes,
    std::size_t          first,
    std::size_t          limit,
    OcclusionNode&       parent) noexcept {
    /*
     * Replicate the last real box so a partial parent never reads the next level.
     */
    const auto& a = nodes[first];
    const auto& b = nodes[std::min(first + 1, limit - 1)];
    const auto& c = nodes[std::min(first + 2, limit - 1)];
    const auto& d = nodes[std::min(first + 3, limit - 1)];
    for (int axis = 0; axis < 3; ++axis) {
#if defined(__ARM_NEON) && defined(__aarch64__)
        /*
         * Pairwise reductions yield one extremum per child after two instructions
         * along each dependency chain, with no scalar extraction or transpose.
         */
        const auto lowAB  = vpminq_f32(vld1q_f32(a.low_[axis]), vld1q_f32(b.low_[axis]));
        const auto lowCD  = vpminq_f32(vld1q_f32(c.low_[axis]), vld1q_f32(d.low_[axis]));
        const auto highAB = vpmaxq_f32(vld1q_f32(a.high_[axis]), vld1q_f32(b.high_[axis]));
        const auto highCD = vpmaxq_f32(vld1q_f32(c.high_[axis]), vld1q_f32(d.high_[axis]));
        vst1q_f32(parent.low_[axis], vpminq_f32(lowAB, lowCD));
        vst1q_f32(parent.high_[axis], vpmaxq_f32(highAB, highCD));
#elif defined(__SSE2__) || defined(_M_X64)
        /*
         * Transposing four aligned child rows permits lane-wise SSE2 reductions.
         */
        auto l0 = _mm_load_ps(a.low_[axis]);
        auto l1 = _mm_load_ps(b.low_[axis]);
        auto l2 = _mm_load_ps(c.low_[axis]);
        auto l3 = _mm_load_ps(d.low_[axis]);
        _MM_TRANSPOSE4_PS(l0, l1, l2, l3);
        _mm_store_ps(parent.low_[axis], _mm_min_ps(_mm_min_ps(l0, l1), _mm_min_ps(l2, l3)));
        auto h0 = _mm_load_ps(a.high_[axis]);
        auto h1 = _mm_load_ps(b.high_[axis]);
        auto h2 = _mm_load_ps(c.high_[axis]);
        auto h3 = _mm_load_ps(d.high_[axis]);
        _MM_TRANSPOSE4_PS(h0, h1, h2, h3);
        _mm_store_ps(parent.high_[axis], _mm_max_ps(_mm_max_ps(h0, h1), _mm_max_ps(h2, h3)));
#else
        /*
         * Preserve the same grouping and duplicate lanes on scalar targets.
         */
        const OcclusionNode* children[] = {&a, &b, &c, &d};
        for (unsigned lane = 0; lane < 4; ++lane) {
            const auto* low         = children[lane]->low_[axis];
            const auto* high        = children[lane]->high_[axis];
            parent.low_[axis][lane] = std::min(std::min(low[0], low[1]), std::min(low[2], low[3]));
            parent.high_[axis][lane] =
                std::max(std::max(high[0], high[1]), std::max(high[2], high[3]));
        }
#endif
    }
}

}

#endif
