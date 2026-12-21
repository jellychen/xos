/**
 * @file trace-bvh.cc
 * @brief Build a threaded triangle BVH and traverse it in preorder or by distance.
 */

#include "trace-bvh.h"
#include "../core/parallel-work.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#if defined(NXR_RENDER_NERION_PARALLEL)
#include <oneapi/tbb/parallel_invoke.h>
#endif

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Bounds and population of one surface-area split candidate.
 */
struct BvhBin {
    /**
     * @brief Empty bounds expand to the extents of all accumulated triangles.
     */
    glm::vec3 low_{std::numeric_limits<float>::infinity()};
    glm::vec3 high_{-std::numeric_limits<float>::infinity()};

    /**
     * @brief Number of primitive references represented by the bounds.
     */
    std::uint32_t count_{};

    /**
     * @brief Merge a nonempty bin into this candidate.
     * @param bin Candidate to accumulate.
     */
    void Include(const BvhBin& bin) noexcept {
        low_  = glm::min(low_, bin.low_);
        high_ = glm::max(high_, bin.high_);
        count_ += bin.count_;
    }

    /**
     * @brief Estimate traversal cost from the surface area and primitive population.
     * @return Half surface area weighted by primitive count.
     */
    [[nodiscard]] float Cost() const noexcept {
        if (count_ == 0) {
            return 0;
        }
        const auto size = high_ - low_;
        return float(count_) * (size.x * size.y + size.x * size.z + size.y * size.z);
    }
};

/**
 * @brief Partition a range using binned SAH, with a balanced fallback for degenerate bounds.
 * @param indices Triangle indices to reorder in place.
 * @param bounds Precomputed per-triangle bounds in original submission order.
 * @param centerLow Minimum box centroid in this subtree.
 * @param centerHigh Maximum box centroid in this subtree.
 * @param depth Current depth, used to bound pathological split costs.
 * @return Left subtree size, strictly smaller than the input range.
 */
std::size_t PartitionNodes(
    std::span<std::uint32_t> indices,
    std::span<const BvhBin>  bounds,
    glm::vec3                centerLow,
    glm::vec3                centerHigh,
    unsigned                 depth) {
    constexpr int kBins  = 12;
    const auto    extent = centerHigh - centerLow;
    const int     xy     = extent.x >= extent.y ? 0 : 1;
    const int     axis   = extent[xy] >= extent.z ? xy : 2;
    const auto    center = [&](std::uint32_t index) {
        return bounds[index].low_[axis] * 0.5f + bounds[index].high_[axis] * 0.5f;
    };
    if (indices.size() >= 8 && extent[axis] > 0 && std::isfinite(extent[axis]) && depth < 32) {
        const auto binIndex = [&](std::uint32_t index) {
            const auto fraction = (center(index) - centerLow[axis]) / extent[axis];
            return std::clamp(static_cast<int>(fraction * kBins), 0, kBins - 1);
        };
        std::array<BvhBin, kBins> bins{};
        for (const auto index : indices) {
            bins[binIndex(index)].Include(bounds[index]);
        }
        std::array<float, kBins - 1> rightCosts{};
        BvhBin                       right;
        for (int i = kBins - 1; i > 0; --i) {
            right.Include(bins[i]);
            rightCosts[i - 1] = right.Cost();
        }
        BvhBin left;
        float  best = std::numeric_limits<float>::infinity();
        int    cut  = -1;
        for (int i = 0; i + 1 < kBins; ++i) {
            left.Include(bins[i]);
            const auto cost = left.Cost() + rightCosts[i];
            if (left.count_ > 0 && left.count_ < indices.size() && cost < best) {
                best = cost;
                cut  = i;
            }
        }
        if (cut >= 0) {
            const auto partition = std::partition(
                indices.begin(), indices.end(), [&](auto index) { return binIndex(index) <= cut; });
            if (partition != indices.begin() && partition != indices.end()) {
                return static_cast<std::size_t>(partition - indices.begin());
            }
        }
    }
    const auto middle = indices.size() / 2;
    if (extent[axis] > 0) {
        std::nth_element(
            indices.begin(), indices.begin() + middle, indices.end(), [&](auto first, auto second) {
                return center(first) < center(second);
            });
    }
    return middle;
}

/**
 * @brief Build one subtree, storing each child immediately after its parent or sibling.
 * @param nodes Preallocated depth-first destination for this subtree.
 * @param offset Absolute index of the subtree root.
 * @param indices Indices of triangles in this subtree, partitioned in place.
 * @param bounds Per-triangle bounds in stable submission order.
 * @param depth Current depth.
 * @param stop Render cancellation token.
 */
void WriteNodes(
    std::span<TraceNode>     nodes,
    std::size_t              offset,
    std::span<std::uint32_t> indices,
    std::span<const BvhBin>  bounds,
    unsigned                 depth,
    TraceStopToken           stop) {
    if (stop.stop_requested()) {
        return;
    }
    BvhBin box;
    auto   centerLow  = box.low_;
    auto   centerHigh = box.high_;
    for (std::size_t i = 0; i < indices.size(); ++i) {
        if ((i & 4095u) == 0 && stop.stop_requested()) {
            return;
        }
        const auto& bin = bounds[indices[i]];
        box.Include(bin);
        const auto center = bin.low_ * 0.5f + bin.high_ * 0.5f;
        centerLow         = glm::min(centerLow, center);
        centerHigh        = glm::max(centerHigh, center);
    }
    nodes.front() = {
        box.low_,
        static_cast<std::uint32_t>(offset + nodes.size()),
        box.high_,
        indices.size() == 1 ? indices.front() : TraceHit::miss_};
    if (indices.size() == 1) {
        return;
    }
    const auto mid         = PartitionNodes(indices, bounds, centerLow, centerHigh, depth);
    const auto rightOffset = 2 * mid;
    // Each child owns a disjoint span of 2N-1 nodes, so parallel builds retain preorder.
    const auto left = [&] {
        WriteNodes(
            nodes.subspan(1, rightOffset - 1),
            offset + 1,
            indices.first(mid),
            bounds,
            depth + 1,
            stop);
    };
    const auto right = [&] {
        WriteNodes(
            nodes.subspan(rightOffset),
            offset + rightOffset,
            indices.subspan(mid),
            bounds,
            depth + 1,
            stop);
    };
#if defined(NXR_RENDER_NERION_PARALLEL)
    // Keep large child partitions parallel without scheduling cache-sized subtrees as tasks.
    if (depth < 2 && std::min(mid, indices.size() - mid) >= 65536) {
        oneapi::tbb::parallel_invoke(left, right);
        return;
    }
#endif
    left();
    right();
}

/**
 * @brief Test three ray slabs together when all reciprocal directions are finite.
 * @param node Bounds of the current subtree.
 * @param ray World-space query and lower distance bound.
 * @param inverse Finite reciprocals shared by the entire traversal.
 * @param limit Distance to the closest crossing so far.
 * @return Entry distance, or infinity if the box misses the ray segment.
 */
float FiniteEntry(
    const TraceNode& node,
    const TraceRay&  ray,
    glm::vec3        inverse,
    float            limit) noexcept {
#if defined(__aarch64__) && defined(__ARM_NEON)
    /*
     * The fourth lane clips the interval to the ray segment. Never use the
     * threaded node indices as floating-point values in the reduction.
     */
    const float32x4_t origin = {ray.origin_.x, ray.origin_.y, ray.origin_.z, 0};
    const float32x4_t scale  = {inverse.x, inverse.y, inverse.z, 0};
    const float32x4_t low    = {node.minimum_.x, node.minimum_.y, node.minimum_.z, 0};
    const float32x4_t high   = {node.maximum_.x, node.maximum_.y, node.maximum_.z, 0};
    const auto        a      = vmulq_f32(vsubq_f32(low, origin), scale);
    const auto        b      = vmulq_f32(vsubq_f32(high, origin), scale);
    const auto        near   = vsetq_lane_f32(ray.origin_.w, vminq_f32(a, b), 3);
    const auto        far    = vsetq_lane_f32(limit, vmaxq_f32(a, b), 3);
    const float       entry  = vmaxvq_f32(near);
    const float       exit   = vminvq_f32(far);
#else
    const auto a     = (node.minimum_ - glm::vec3{ray.origin_}) * inverse;
    const auto b     = (node.maximum_ - glm::vec3{ray.origin_}) * inverse;
    const auto near  = glm::min(a, b);
    const auto far   = glm::max(a, b);
    const auto entry = std::max(std::max(near.x, near.y), std::max(near.z, ray.origin_.w));
    const auto exit  = std::min(std::min(far.x, far.y), std::min(far.z, limit));
#endif
    return entry <= exit ? entry : std::numeric_limits<float>::infinity();
}

/**
 * @brief Intersect an axis-aligned box, including exactly parallel rays on its boundary.
 * @param node Bounds of the current subtree.
 * @param ray Normalized query with the current lower bound.
 * @param inverse Inverse direction computed once per ray.
 * @param limit Current best distance.
 * @return True when the box overlaps the remaining ray interval.
 */
bool IntersectsBounds(
    const TraceNode& node,
    const TraceRay&  ray,
    glm::vec3        inverse,
    float            limit) noexcept {
    auto near = ray.origin_.w;
    auto far  = limit;
    for (int axis = 0; axis < 3; ++axis) {
        const float origin    = ray.origin_[axis];
        const float direction = ray.direction_[axis];
        if (direction == 0) {
            if (origin < node.minimum_[axis] || origin > node.maximum_[axis]) {
                return false;
            }
            continue;
        }
        const auto  lower  = node.minimum_[axis] - origin;
        const auto  upper  = node.maximum_[axis] - origin;
        const auto  finite = std::isfinite(inverse[axis]);
        const float a      = finite ? lower * inverse[axis] : lower / direction;
        const float b      = finite ? upper * inverse[axis] : upper / direction;
        near               = std::max(near, std::min(a, b));
        far                = std::min(far, std::max(a, b));
    }
    return near <= far;
}

/**
 * @brief Test a triangle without face culling, leaving surface policy to the integrator.
 * @param triangle Triangle in world space.
 * @param ray Ray with its lower bound.
 * @param index Triangle index returned to shading.
 * @param hit Current closest crossing, or a miss with an open upper bound.
 * @param earlier Prefer this leaf for an exact tie with a later preorder leaf.
 * @return True when this triangle replaced the previous hit.
 */
bool IntersectPrimitive(
    const TracePrimitive& triangle,
    const TraceRay&       ray,
    std::uint32_t         index,
    TraceHit&             hit,
    bool                  earlier = false) noexcept {
    const auto  origin      = glm::vec3{ray.origin_};
    const auto  direction   = glm::vec3{ray.direction_};
    const auto  a           = glm::vec3{triangle.positions_[0]};
    const auto  ab          = glm::vec3{triangle.positions_[1]} - a;
    const auto  ac          = glm::vec3{triangle.positions_[2]} - a;
    const auto  p           = glm::cross(direction, ac);
    const float determinant = glm::dot(ab, p);
    if (determinant == 0) {
        return false;
    }
    const auto  delta = origin - a;
    const auto  q     = glm::cross(delta, ab);
    const float u     = glm::dot(delta, p) / determinant;
    const float v     = glm::dot(direction, q) / determinant;
    const float t     = glm::dot(ac, q) / determinant;
    if (u >= 0 && v >= 0 && u + v <= 1 && t >= ray.origin_.w &&
        (t < hit.distance_ || (earlier && t == hit.distance_))) {
        hit = {t, u, v, index};
        return true;
    }
    return false;
}

/**
 * @brief Visit nearer boxes first so a surface can reject whole subtrees behind it.
 * @param nodes Tree produced by WriteNodes, in preorder.
 * @param primitives World triangles addressed by the leaves.
 * @param ray Current ray interval.
 * @param inverse Precomputed finite reciprocal directions.
 * @return Nearest hit, with coincident surfaces resolved in original tree order.
 */
TraceHit TraceNearFirst(
    std::span<const TraceNode>      nodes,
    std::span<const TracePrimitive> primitives,
    const TraceRay&                 ray,
    glm::vec3                       inverse) noexcept {
    TraceHit hit{ray.direction_.w};
    if (nodes.empty() || !std::isfinite(FiniteEntry(nodes[0], ray, inverse, hit.distance_))) {
        return hit;
    }

    /*
     * The builder uses up to 32 SAH levels followed by balanced splits of
     * at most 2^31 leaves. Only overlapping child intervals need a stack slot.
     */
    std::uint32_t pending[64];
    float         entries[64];
    unsigned      depth    = 0;
    std::uint32_t index    = 0;
    std::uint32_t previous = 0;
    for (;;) {
        const auto id = nodes[index].primitive_;
        if (id == TraceHit::miss_) {
            const auto left  = index + 1;
            const auto right = nodes[left].escape_;
            const auto a     = FiniteEntry(nodes[left], ray, inverse, hit.distance_);
            const auto b     = FiniteEntry(nodes[right], ray, inverse, hit.distance_);
            if (std::isfinite(std::min(a, b))) {
                if (std::isfinite(std::max(a, b))) {
                    pending[depth] = a <= b ? right : left;
                    entries[depth] = std::max(a, b);
                    ++depth;
                }
                index = a <= b ? left : right;
                continue;
            }
        } else if (IntersectPrimitive(primitives[id], ray, id, hit, index < previous)) {
            previous = index;
        }

        /*
         * Keep equal distances: a deferred coplanar primitive may win the
         * original preorder tie, including a duplicate with another material.
         */
        do {
            if (depth == 0) {
                return hit;
            }
            --depth;
        } while (entries[depth] > hit.distance_);
        index = pending[depth];
    }
}

}  // namespace

/**
 * @brief Build an immutable BVH in preorder with skip links.
 * @param primitives Stable world-space triangles.
 * @param stop Cancellation token for the current render.
 * @return Packed BVH or an empty result when cancelled.
 * @throws std::length_error If the GPU node index space would overflow.
 */
std::vector<TraceNode> BuildTraceBvh(
    std::span<const TracePrimitive> primitives,
    TraceStopToken                  stop) {
    if (primitives.empty() || stop.stop_requested()) {
        return {};
    }
    if (primitives.size() > TraceHit::miss_ / 2) {
        throw std::length_error("Trace BVH exceeds the node index range");
    }
    std::vector<BvhBin>        bounds(primitives.size());
    std::vector<std::uint32_t> indices(primitives.size());
    const auto                 prepare = [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) {
            if ((i & 1023u) == 0 && stop.stop_requested()) {
                return;
            }
            indices[i] = static_cast<std::uint32_t>(i);
            auto& box  = bounds[i];
            box.count_ = 1;
            for (const auto& position : primitives[i].positions_) {
                box.low_  = glm::min(box.low_, glm::vec3{position});
                box.high_ = glm::max(box.high_, glm::vec3{position});
            }
        }
    };
    if (kParallelWorkEnabled && primitives.size() >= 4096) {
        ParallelForRanges(std::size_t{}, primitives.size(), 1024, prepare);
    } else {
        prepare(0, primitives.size());
    }
    if (stop.stop_requested()) {
        return {};
    }
    std::vector<TraceNode> nodes(2 * indices.size() - 1);
    WriteNodes(nodes, 0, indices, bounds, 0, stop);
    if (stop.stop_requested()) {
        nodes.clear();
    }
    return nodes;
}

/**
 * @brief Traverse the software BVH, pruning with the nearest hit so far.
 * @param nodes Preorder acceleration nodes.
 * @param primitives Source triangles.
 * @param ray Query in world space.
 * @return Closest crossing or a miss.
 */
TraceHit TraceClosest(
    std::span<const TraceNode>      nodes,
    std::span<const TracePrimitive> primitives,
    const TraceRay&                 ray) noexcept {
    const auto inverse = 1.0f / glm::vec3{ray.direction_};
    /*
     * Beyond the cache budget, rejecting a distant subtree saves many
     * scattered reads. Small trees favor the cheaper threaded loop.
     */
    constexpr std::size_t kLinearBudget = 8u * 1024u * 1024u;
    const bool            regular =
        std::isfinite(inverse.x) && std::isfinite(inverse.y) && std::isfinite(inverse.z);
    if (regular && nodes.size_bytes() > kLinearBudget) {
        return TraceNearFirst(nodes, primitives, ray, inverse);
    }

    /*
     * Resolve the slab test before the loop. Exactly parallel rays on a
     * face and reciprocal overflows require the explicit scalar interval.
     */
    const auto traverse = [&]<bool Regular>() {
        TraceHit hit{ray.direction_.w};
        for (std::size_t index = 0; index < nodes.size();) {
            const auto& node = nodes[index];
            const bool  intersects =
                Regular ? std::isfinite(FiniteEntry(node, ray, inverse, hit.distance_))
                         : IntersectsBounds(node, ray, inverse, hit.distance_);
            if (!intersects) {
                index = node.escape_;
                continue;
            }
            if (node.primitive_ != TraceHit::miss_) {
                IntersectPrimitive(primitives[node.primitive_], ray, node.primitive_, hit);
            }
            ++index;
        }
        return hit;
    };
    return regular ? traverse.operator()<true>() : traverse.operator()<false>();
}

}  // namespace XOS::Nerion::Detail
