/**
 * @file occlusion.cc
 * @brief Allocation-free segment visibility and nearest-hit traversal of local triangles.
 */

#include "occlusion.h"

#include "geometry.h"
#include "lazy.h"
#include "pair.h"
#include "parallel.h"
#include "slabs.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

namespace XOS::TS {
namespace {

using Detail::Geometry;
using Detail::LocalRay;
using Detail::OcclusionNode;
using Detail::OcclusionTriangle;

/**
 * @brief Checks every coordinate before using it as an input to ray arithmetic.
 * @param value World-space point or direction.
 * @return True if all three coordinates are finite.
 */
[[nodiscard]] bool IsFinite(glm::vec3 value) noexcept {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

/**
 * @brief Shears one corner so the local ray projects onto the origin of the XY plane.
 * @param ray Projection axes and precomputed slopes.
 * @param corner Original stored triangle vertex.
 * @return Sheared transverse coordinates and unscaled dominant-axis distance.
 */
[[nodiscard]] glm::dvec3 Project(const LocalRay& ray, glm::vec3 corner) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    /*
     * Retaining the original corners gives exactly the same projection for a
     * shared vertex even when the adjacent triangle has opposite edge order.
     */
    const auto   delta = glm::dvec3(corner) - ray.origin_;
    const double depth = delta[ray.z_];
    return {delta[ray.x_] - ray.shear_x_ * depth, delta[ray.y_] - ray.shear_y_ * depth, depth};
}

/**
 * @brief Evaluates two-sided projected edge functions including shared edges and vertices.
 * @param ray Local ray with a nonzero dominant direction.
 * @param face Three model-space corners.
 * @return Ray parameter on the face or infinity for an exterior or parallel ray.
 */
[[nodiscard]] double Parameter(const LocalRay& ray, const OcclusionTriangle& face) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    /*
     * Keep products separate so reversing an edge negates its determinant exactly.
     * Opposing signs put the projection outside. A zero sum means no isolated hit.
     */
    constexpr double kMiss = std::numeric_limits<double>::infinity();
    const auto       a     = Project(ray, face.a_);
    const auto       b     = Project(ray, face.b_);
    const auto       c     = Project(ray, face.c_);
    const double     u     = b.x * c.y - b.y * c.x;
    const double     v     = c.x * a.y - c.y * a.x;
    const double     w     = a.x * b.y - a.y * b.x;
    if ((u < 0 || v < 0 || w < 0) && (u > 0 || v > 0 || w > 0)) {
        return kMiss;
    }
    const double determinant = u + v + w;
    if (determinant == 0) {
        return kMiss;
    }
    return ((u * a.z + v * b.z + w * c.z) / determinant) * ray.scale_z_;
}

/**
 * @brief Removes the nearest child from a nonempty four-bit intersection mask.
 * @param mask Intersecting siblings, updated in place.
 * @param entries Slab distances used only for ordering.
 * @return Chosen child lane in [0, 4).
 */
[[nodiscard]] unsigned PopNearest(unsigned& mask, const float* entries) noexcept {
    /*
     * Most nodes have a single candidate. Scan remaining bits only at overlaps.
     */
    unsigned best = std::countr_zero(mask);
    for (auto rest = mask & (mask - 1); rest; rest &= rest - 1) {
        const unsigned lane = std::countr_zero(rest);
        if (entries[lane] < entries[best]) {
            best = lane;
        }
    }
    mask &= ~(1u << best);
    return best;
}

/**
 * @brief Shortens the ray after an accepted hit, resolving exact ties in source order.
 * @param geometry Stored ordinal mapping.
 * @param index Packed candidate number.
 * @param count Sentinel used until the first accepted hit.
 * @param distance Candidate world-space ray parameter.
 * @param best Current nearest packed triangle, updated on improvement.
 * @param limit Inclusive distance bound, reduced only on success.
 */
void Consider(
    const Geometry& geometry,
    std::uint32_t   index,
    std::uint32_t   count,
    double          distance,
    std::uint32_t&  best,
    double&         limit) noexcept {
    if (!(distance >= 0 && distance <= limit) || !std::isfinite(distance)) {
        return;
    }
    if (distance < limit || best == count || geometry.Source(index) < geometry.Source(best)) {
        best  = index;
        limit = distance;
    }
}

/**
 * @brief One live sight line or picking ray with its own fixed traversal stack.
 * @details At most 15 levels fit a 32-bit triangle count. Each descent defers
 * at most three siblings, so stack capacity is independent of input size.
 */
struct Traversal {
    /**
     * @brief Model-space ray coefficients shared by all steps of this traversal.
     */
    LocalRay ray_;

    /**
     * @brief Destination byte in the caller's batch, unused for standalone rays.
     */
    std::size_t target_;

    /**
     * @brief Node to visit next, initially the root of the current hierarchy.
     */
    std::uint32_t current_;

    /**
     * @brief Number of deferred siblings in the initialized prefix of the stack.
     */
    unsigned used_ = 0;

    /**
     * @brief Deferred node indices in reverse visit order, written only on overlap.
     */
    std::array<std::uint32_t, 48> pending_;

    /**
     * @brief Starts a ray at the root without clearing unused stack entries.
     * @param root Active hierarchy root.
     * @param origin Local eye, near-plane point or picking origin.
     * @param direction Nonzero displacement in model space.
     * @param target Output offset for a batch, zero for standalone rays.
     */
    Traversal(
        std::uint32_t     root,
        const glm::dvec3& origin,
        const glm::dvec3& direction,
        std::size_t       target = 0) noexcept
        : ray_(origin, direction), target_(target), current_(root) {
    }
};

/**
 * @brief Tests the intersected leaf runs of one bottom node in near-first order.
 * @tparam Any Accept the first open-segment blocker instead of resolving a nearest hit.
 * @param node Bottom node with up to sixteen triangles.
 * @param mask Intersected leaf lanes, nonzero on entry.
 * @param entries Approximate entry distances used for ordering only.
 * @param geometry Packed faces and optional source ordinals.
 * @param count Active face count and initial miss sentinel.
 * @param ray Precomputed model-space ray.
 * @param best Receives the blocking or closest packed triangle number.
 * @param limit Open segment end or inclusive nearest-hit limit, shortened on a closer hit.
 * @return True when a blocker ends the entire visibility traversal.
 */
template <bool Any>
[[nodiscard]] bool TestLeaves(
    const OcclusionNode& node,
    unsigned             mask,
    const float*         entries,
    const Geometry&      geometry,
    std::uint32_t        count,
    const LocalRay&      ray,
    std::uint32_t&       best,
    double&              limit) noexcept {
    do {
        const auto        lane  = PopNearest(mask, entries);
        const std::size_t first = node.first_ + 4 * lane;
        const auto        last  = std::min<std::size_t>(first + 4, count);
        auto              index = first;
#if defined(__ARM_NEON) && defined(__aarch64__)
        /*
         * Two independent double lanes preserve the same projected edge equations
         * as the scalar tail. Only candidates need the final distance test.
         */
        for (; index + 1 < last; index += 2) {
            const auto left  = geometry.Load(index);
            const auto right = geometry.Load(index + 1);
            double     distances[2];
            const auto candidates =
                ray.z_ == 2 ? Detail::IntersectPair<2>(ray, left, right, distances)
                            : (ray.z_ == 1 ? Detail::IntersectPair<1>(ray, left, right, distances)
                                           : Detail::IntersectPair<0>(ray, left, right, distances));
            for (auto bits = candidates; bits; bits &= bits - 1) {
                const auto offset = std::countr_zero(bits);
                const auto face   = static_cast<std::uint32_t>(index + offset);
                if constexpr (Any) {
                    if (distances[offset] > 0 && distances[offset] < limit) {
                        best = face;
                        return true;
                    }
                } else {
                    Consider(geometry, face, count, distances[offset], best, limit);
                }
            }
        }
#endif

        /*
         * Handle the unpaired tail and platforms without two-lane projection.
         */
        for (; index < last; ++index) {
            const auto   face = geometry.Load(index);
            const double t    = Parameter(ray, face);
            if constexpr (Any) {
                if (t > 0 && t < limit) {
                    best = static_cast<std::uint32_t>(index);
                    return true;
                }
            } else {
                Consider(geometry, static_cast<std::uint32_t>(index), count, t, best, limit);
            }
        }
    } while (mask);
    return false;
}

/**
 * @brief Advances through one node, keeping the next child in the active state.
 * @tparam Any Stop on the first open-segment blocker when true.
 * @tparam Batch Prefetch the next node while independent rays process their nodes.
 * @param nodes Immutable level storage.
 * @param geometry Borrowed packed geometry and optional source permutation.
 * @param count Active face count, including the final partial group.
 * @param state Current ray, next node and its deferred siblings.
 * @param best Packed hit index, initialized to count for a miss.
 * @param limit Far parameter, shortened to the closest hit for picking.
 * @return True when another node remains to be visited.
 */
template <bool Any, bool Batch>
[[nodiscard]] inline bool Advance(
    OcclusionNode*  nodes,
    const Geometry& geometry,
    std::uint32_t   count,
    Traversal&      state,
    std::uint32_t&  best,
    double&         limit) noexcept {
    /*
     * Always retest deferred nodes with the latest distance bound. Rounded
     * entries are valid for ordering, but cannot safely reject a grazing hit.
     */
    auto& node = nodes[state.current_];
    if (geometry.built_ &&
        std::atomic_ref(node.state_).load(std::memory_order_acquire) != Detail::kReadyNode) {
        Detail::ExpandNode(nodes, state.current_, geometry, count);
    }
    float    entries[4];
    unsigned mask = Detail::Slabs(node, state.ray_, limit, entries);
    if (mask && !node.leaves_) {
        const auto lane = PopNearest(mask, entries);
        while (mask) {
            state.pending_[state.used_++] = node.first_ + std::countr_zero(mask);
            mask &= mask - 1;
        }
        state.current_ = node.first_ + lane;
    } else {
        if (mask &&
            TestLeaves<Any>(node, mask, entries, geometry, count, state.ray_, best, limit)) {
            return false;
        }
        if (!state.used_) {
            return false;
        }
        state.current_ = state.pending_[--state.used_];
    }

#if defined(__clang__) || defined(__GNUC__)
    /*
     * The bottom level starts at offset zero. Its node number gives the first
     * index triple before the node arrives. Keep both hints inside the live
     * buffer even for a final partial group. No input padding is required.
     */
    if constexpr (Batch) {
        __builtin_prefetch(nodes + state.current_, 0, 2);
    }
    if (state.current_ <= (count - 1) / 16 && geometry.vertices_) {
        const auto  start   = 16 * state.current_;
        const auto* indices = geometry.faces_ + 3 * std::size_t(start);
        __builtin_prefetch(indices, 0, 2);
        if (count - start > 10) {
            __builtin_prefetch(indices + 32, 0, 2);
        }
    }
#endif
    return true;
}

/**
 * @brief Completes one standalone traversal without switching between rays.
 * @tparam Any Search only for an interior blocker when true.
 * @param nodes Immutable level storage.
 * @param root Active root offset in the node array.
 * @param geometry Packed geometry with optional original ordinals.
 * @param count Active face count and initial miss sentinel.
 * @param origin Model-space ray start.
 * @param direction Nonzero displacement in model space.
 * @param limit Open visibility endpoint or inclusive picking distance, updated on a hit.
 * @return Packed hit index, or count on a miss.
 */
template <bool Any>
[[nodiscard]] std::uint32_t Trace(
    OcclusionNode*    nodes,
    std::uint32_t     root,
    const Geometry&   geometry,
    std::uint32_t     count,
    const glm::dvec3& origin,
    const glm::dvec3& direction,
    double&           limit) noexcept {
    Traversal state(root, origin, direction);
    auto      best = count;
    while (Advance<Any, false>(nodes, geometry, count, state, best, limit)) {
    }
    return best;
}

}

/**
 * @brief Clips a world target and transforms the accepted segment into model space.
 * @param view Per-instance camera and inverse transforms.
 * @param point Finite world coordinates expected for a valid target.
 * @param origin Receives the local start of a valid segment.
 * @param direction Receives the displacement to the local target.
 * @return False for a nonfinite or clipped target, true for any accepted length.
 */
bool Occlusion::PrepareSegment(
    const OcclusionView& view,
    glm::vec3            point,
    glm::dvec3&          origin,
    glm::dvec3&          direction) noexcept {
    if (!IsFinite(point)) {
        return false;
    }

    /*
     * A clip-space Z change is a multiple of a single inverse matrix column.
     * Reuse the local target to recover the near-plane origin without projecting
     * the model or touching the tree. This also handles orthographic cameras.
     */
    const glm::dvec4 world(point, 1);
    const glm::dvec4 local = view.world_to_model_ * world;
    origin                 = view.eye_;
    if (view.clipped_) {
        const auto   clip  = view.world_to_clip_ * world;
        const double depth = clip.z - view.near_z_ * clip.w;
        if (!(clip.w > 0) || std::abs(clip.x) > clip.w || std::abs(clip.y) > clip.w || depth < 0 ||
            clip.z > clip.w) {
            return false;
        }
        const auto start = local - view.clip_z_ * depth;
        if (!(start.w > 0)) {
            return false;
        }
        origin = glm::dvec3(start) / start.w;
    }

    /*
     * Parameter one is the target in either space, even with nonuniform scaling.
     * A zero-length sight line has no interior to occlude.
     */
    direction = glm::dvec3(local) - origin;
    return true;
}

/**
 * @brief Tests one world-space target against the optional frustum and local geometry.
 * @param view Per-instance inverse and camera parameters.
 * @param point Target in world coordinates.
 * @return True for an accepted point with no interior blocker.
 */
bool Occlusion::IsVisible(const OcclusionView& view, glm::vec3 point) const noexcept {
    glm::dvec3 origin, direction;
    if (!PrepareSegment(view, point, origin, direction)) {
        return false;
    }
    if (!count_ || direction == glm::dvec3(0)) {
        return true;
    }
    if (IsBuildPending()) {
        PrepareRanges();
    }
    double         limit = view.end_;
    const Geometry geometry(
        data_, count_, shared_vertices_ != 0, permuted_, lazy_ ? &built_nodes_ : nullptr);
    return Trace<true>(nodes_, root_, geometry, count_, origin, direction, limit) == count_;
}

/**
 * @brief Splits packed world points into disjoint output blocks using the shared pool.
 * @param view Immutable view shared by all blocks.
 * @param points Three floats per target.
 * @param visible Borrowed result storage in original input order.
 * @param parallel Permit multiple workers when enough points amortize scheduling.
 * @throws std::invalid_argument For a size mismatch, before writing any output byte.
 */
void Occlusion::Visibility(
    const OcclusionView&    view,
    std::span<const float>  points,
    std::span<std::uint8_t> visible,
    bool                    parallel) const {
    if (points.size() % 3 || points.size() / 3 != visible.size()) {
        throw std::invalid_argument("Expected one visibility byte per XYZ triple");
    }

    /*
     * Resolve the first real sight line before submitting any jobs to the pool.
     * An entirely clipped batch never pays for a hierarchy. The ready path only
     * tests the publication flag once per batch.
     */
    if (IsBuildPending()) {
        while (!visible.empty()) {
            glm::dvec3 origin, direction;
            const bool accepted =
                PrepareSegment(view, {points[0], points[1], points[2]}, origin, direction);
            if (accepted && direction != glm::dvec3(0)) {
                PrepareRanges();
                break;
            }
            visible.front() = accepted;
            points          = points.subspan(3);
            visible         = visible.subspan(1);
        }
    }

    /*
     * Keep neighboring targets together for coherent upper-level traversal and
     * avoid a queue operation per point. The last block may be partial.
     */
    constexpr std::size_t kBlock = 128;
    const auto            blocks = (visible.size() + kBlock - 1) / kBlock;
    Detail::RunOcclusionJobs(blocks, parallel, [&](std::size_t block) noexcept {
        const auto         end   = std::min((block + 1) * kBlock, visible.size());
        const auto         begin = block * kBlock;
        constexpr unsigned kRays = 8;
        if (end - begin < kRays || count_ < 1024) {
            for (auto i = begin; i < end; ++i) {
                const auto* p = points.data() + 3 * i;
                visible[i]    = IsVisible(view, {p[0], p[1], p[2]});
            }
            return;
        }

        /*
         * Fill a fixed set of independent rays. Reuse each slot immediately on
         * completion. Clipped points and zero-length rays need no stack state.
         */
        const Geometry geometry(
            data_, count_, shared_vertices_ != 0, permuted_, lazy_ ? &built_nodes_ : nullptr);
        std::array<std::optional<Traversal>, kRays> rays;
        auto                                        next = begin;
        unsigned                                    live = (1u << kRays) - 1;
        const auto                                  fill = [&](unsigned lane) noexcept {
            while (next < end) {
                const auto  index = next++;
                const auto* p     = points.data() + 3 * index;
                glm::dvec3  origin, direction;
                if (!PrepareSegment(view, {p[0], p[1], p[2]}, origin, direction)) {
                    visible[index] = 0;
                } else if (direction == glm::dvec3(0)) {
                    visible[index] = 1;
                } else {
                    rays[lane].emplace(root_, origin, direction, index);
                    return;
                }
            }
            live &= ~(1u << lane);
        };
        for (unsigned lane = 0; lane < kRays; ++lane) {
            fill(lane);
        }

        /*
         * Advance one node per live ray. Between successive visits to the same
         * ray the other lanes can issue their own independent memory requests.
         */
        while (live) {
            for (auto work = live; work; work &= work - 1) {
                const auto lane  = std::countr_zero(work);
                auto&      state = *rays[lane];
                auto       best  = count_;
                auto       limit = view.end_;
                if (!Advance<true, true>(nodes_, geometry, count_, state, best, limit)) {
                    visible[state.target_] = best == count_;
                    fill(lane);
                }
            }
        }
    });
}

/**
 * @brief Finds a nearest triangle and reconstructs the result in world units.
 * @param view Instance transform and orientation sign.
 * @param origin World-space ray source.
 * @param direction World vector of arbitrary nonzero magnitude.
 * @param hit Destination changed only upon success.
 * @param maxDistance Inclusive distance limit in world units.
 * @return True for a valid hit, including an origin exactly on the surface.
 */
bool Occlusion::Intersect(
    const OcclusionView& view,
    glm::vec3            origin,
    glm::vec3            direction,
    OcclusionHit&        hit,
    double               maxDistance) const noexcept {
    if (!count_ || !(maxDistance >= 0) || !IsFinite(origin) || !IsFinite(direction) ||
        direction == glm::vec3(0)) {
        return false;
    }

    /*
     * Normalize before applying the inverse linear transform. Renormalizing
     * locally would invalidate distances under nonuniform scale and shear.
     */
    const auto       unit = glm::normalize(glm::dvec3(direction));
    const glm::dmat3 inverse(view.world_to_model_);
    const glm::dvec3 start(view.world_to_model_ * glm::dvec4(origin, 1));
    const auto       local = inverse * unit;
    if (local == glm::dvec3(0)) {
        return false;
    }
    if (IsBuildPending()) {
        PrepareRanges();
    }
    const Geometry geometry(
        data_, count_, shared_vertices_ != 0, permuted_, lazy_ ? &built_nodes_ : nullptr);
    const auto index = Trace<false>(nodes_, root_, geometry, count_, start, local, maxDistance);
    if (index == count_) {
        return false;
    }

    /*
     * Inverse transpose transports a plane normal. The determinant sign restores
     * the winding of the transformed vertices after a reflection.
     */
    const auto       face = geometry.Load(index);
    const glm::dvec3 a(face.a_);
    const auto       normal = glm::cross(glm::dvec3(face.b_) - a, glm::dvec3(face.c_) - a);
    hit.position_           = glm::dvec3(origin) + maxDistance * unit;
    hit.normal_             = view.orientation_ * glm::normalize(glm::transpose(inverse) * normal);
    hit.distance_           = maxDistance;
    hit.triangle_           = geometry.Source(index);
    return true;
}

}
