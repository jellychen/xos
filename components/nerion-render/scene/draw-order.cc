/**
 * @file draw-order.cc
 * @brief Compares compact draw keys before moving full packets into their final positions.
 */

#include "draw-order.h"
#include "../adapter/raster-instance.h"

#include <algorithm>
#include <cstdint>
#include <tuple>
#include <utility>
#include <vector>

#if defined(NXR_RENDER_NERION_PARALLEL)
#include <oneapi/tbb/parallel_sort.h>
#endif

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Material queues in forward rendering order.
 */
enum class DrawQueue : std::uint8_t {
    /**
     * @brief Writes the backdrop before transmission is evaluated.
     */
    OPAQUE,

    /**
     * @brief Samples the opaque backdrop.
     */
    TRANSMISSIVE,

    /**
     * @brief Blends over the opaque and transmissive results.
     */
    BLENDED
};

/**
 * @brief Sorting data that can be moved without touching a draw's transforms or resources.
 */
struct DrawOrderKey {
    /**
     * @brief Camera depth tie breaker. Opaque records store zero to preserve traversal order.
     */
    std::uint64_t sort_id_;

    /**
     * @brief Original zero-based packet index within this camera range.
     */
    std::size_t source_;

    /**
     * @brief Group priority inherited during traversal.
     */
    float group_order_;

    /**
     * @brief Object priority within the group.
     */
    float render_order_;

    /**
     * @brief Negated eye depth so an ascending sort emits distant surfaces first.
     */
    float reverse_depth_;

    /**
     * @brief Render phase selected by the material frozen in the packet.
     */
    DrawQueue queue_;

    /**
     * @brief Check final queue order using the original packet index as the stable tie breaker.
     * @param other Key of a second camera packet.
     * @return True when this packet belongs before the other.
     */
    [[nodiscard]] bool Before(const DrawOrderKey& other) const noexcept {
        return std::tie(queue_, group_order_, render_order_, reverse_depth_, sort_id_, source_) <
               std::tie(
                   other.queue_,
                   other.group_order_,
                   other.render_order_,
                   other.reverse_depth_,
                   other.sort_id_,
                   other.source_);
    }
};

/**
 * @brief Encode the draw's queue and its priorities once for sorting.
 * @param draw Camera packet with resolved material, priority and sort depth.
 * @param source Zero-based packet index before sorting.
 * @return Compact key whose opaque entries retain traversal order within equal priorities.
 */
[[nodiscard]] DrawOrderKey MakeDrawOrderKey(const Draw& draw, std::size_t source) noexcept {
    const auto& material = draw.Material();
    // A transmissive material samples the backdrop even when it also enables alpha blending.
    const auto queue  = material.Transmissive()  ? DrawQueue::TRANSMISSIVE
                        : material.Transparent() ? DrawQueue::BLENDED
                                                 : DrawQueue::OPAQUE;
    const bool opaque = queue == DrawQueue::OPAQUE;
    return {
        opaque ? 0 : draw.sort_id_,
        source,
        draw.group_order_,
        draw.render_order_,
        opaque ? 0.0f : -draw.sort_depth_,
        queue};
}

/**
 * @brief Sort keys with the same total order in threaded and serial builds.
 * @param keys Mutable keys for the camera range known to contain an inversion.
 */
void SortDrawKeys(std::span<DrawOrderKey> keys) {
    // The source index in Before() gives both algorithms the same order at equal priorities.
    const auto Before = [](const DrawOrderKey& left, const DrawOrderKey& right) {
        return left.Before(right);
    };
#if defined(NXR_RENDER_NERION_PARALLEL)
    // Leave small queues on the calling thread so scheduling does not dominate.
    constexpr std::size_t kParallelThreshold = 65536;
    if (keys.size() >= kParallelThreshold) {
        oneapi::tbb::parallel_sort(keys.begin(), keys.end(), Before);
        return;
    }
#endif
    std::ranges::sort(keys, Before);
}

/**
 * @brief Move packets along the disjoint cycles of the sorted index permutation.
 * @param draws Packets to rearrange without destroying their owning resource references.
 * @param keys Sorted keys, updated in place to mark positions already visited.
 */
void ApplyDrawOrder(std::span<Draw> draws, std::span<DrawOrderKey> keys) {
    for (std::size_t first = 0; first < keys.size(); ++first) {
        // Identity entries and cycles already traversed need no packet moves.
        if (keys[first].source_ == first) {
            continue;
        }
        auto packet = std::move(draws[first]);
        auto target = first;
        auto source = keys[target].source_;
        // Each target names the old packet that belongs there. The saved packet closes the cycle.
        while (source != first) {
            draws[target]        = std::move(draws[source]);
            keys[target].source_ = target;
            target               = source;
            source               = keys[target].source_;
        }
        draws[target]        = std::move(packet);
        keys[target].source_ = target;
    }
}

}  // namespace

/**
 * @brief Order draws using compact keys only when traversal produced an inversion.
 * @param draws Camera packets in their original traversal order.
 * @return Offset of the opaque backdrop's first consumer, if present.
 */
std::optional<std::size_t> OrderDraws(std::span<Draw> draws) {
    // An empty camera queue has no order or backdrop to resolve.
    if (draws.empty()) {
        return std::nullopt;
    }

    auto previous = MakeDrawOrderKey(draws.front(), 0);
    auto firstGlass =
        previous.queue_ == DrawQueue::TRANSMISSIVE ? std::optional<std::size_t>{0} : std::nullopt;
    std::size_t next = 1;
    if (previous.queue_ == DrawQueue::OPAQUE) {
        // A rigid range shares the opaque sort priorities and is already in source order.
        next             = RigidInstanceAdvance(draws.front(), draws.size());
        previous.source_ = next - 1;
    }
    while (next < draws.size()) {
        const auto key = MakeDrawOrderKey(draws[next], next);
        // Already ordered inputs require no temporary storage and no draw moves.
        if (key.Before(previous)) {
            break;
        }
        if (key.queue_ == DrawQueue::TRANSMISSIVE && previous.queue_ == DrawQueue::OPAQUE) {
            firstGlass = next;
        }
        previous = key;
        // Blend depth can differ per placement. Only jump over certified opaque continuations.
        next += key.queue_ == DrawQueue::OPAQUE
                    ? RigidInstanceAdvance(draws[next], draws.size() - next)
                    : 1;
        previous.source_ = next - 1;
    }
    if (next == draws.size()) {
        return firstGlass;
    }

    std::vector<DrawOrderKey> keys;
    keys.reserve(draws.size());
    for (std::size_t index = 0; index < draws.size(); ++index) {
        keys.push_back(MakeDrawOrderKey(draws[index], index));
    }
    SortDrawKeys(keys);
    const auto firstNonOpaque = std::ranges::partition_point(
        keys, [](const DrawOrderKey& key) { return key.queue_ == DrawQueue::OPAQUE; });
    firstGlass = firstNonOpaque != keys.end() && firstNonOpaque->queue_ == DrawQueue::TRANSMISSIVE
                     ? std::optional{static_cast<std::size_t>(firstNonOpaque - keys.begin())}
                     : std::nullopt;
    ApplyDrawOrder(draws, keys);
    return firstGlass;
}

}  // namespace XOS::Nerion::Detail
