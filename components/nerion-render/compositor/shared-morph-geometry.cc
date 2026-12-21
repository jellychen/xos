/**
 * @file shared-morph-geometry.cc
 * @brief Reuse one mesh pose where many native placements would repeat the same work.
 */

#include "shared-morph-geometry.h"

#include "../scene/morph-deltas.h"
#include "../adapter/raster-instance.h"

#include <algorithm>
#include <new>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Amortize building the extra vertex stream over enough repeated vertex work.
 */
constexpr std::size_t kMinimumPlacements = 32;
constexpr std::size_t kMinimumVertexWork = 32768;

/**
 * @brief Bound renderer-local geometry retention and rejected-pose memoization.
 */
constexpr std::size_t kCacheBytes   = 8 * 1024 * 1024;
constexpr std::size_t kCacheEntries = 32;

}  // namespace

/**
 * @brief Substitute a shared pose after visibility and all authored material choices are resolved.
 * @param draws Ordered camera and auxiliary packets for the current submission.
 */
void SharedMorphGeometry::Prepare(std::span<Draw> draws) {
    std::erase_if(entries_, [&](const Entry& entry) {
        if (!entry.source_.expired()) {
            return false;
        }
        bytes_ -= entry.bytes_;
        return true;
    });
    for (std::size_t first = 0; first < draws.size();) {
        const auto& draw = draws[first];
        if (draw.Morph().empty() || draw.Material().alpha_hash_ || !CanBatchRasterInstance(draw) ||
            draw.geometry_->Topology() != PrimitiveTopology::TRIANGLES) {
            ++first;
            continue;
        }
        // Alpha hash uses bind-pose position. Its packet must retain the original vertex stream.
        // Runs only include an identical pose and geometry from one authored material group.
        std::size_t end = first + 1;
        for (; end < draws.size(); ++end) {
            const auto& next = draws[end];
            if (next.instance_group_ != draw.instance_group_ || next.geometry_ != draw.geometry_ ||
                next.pose_ != draw.pose_ || next.Material().alpha_hash_) {
                break;
            }
        }
        const auto count = end - first;
        if (count >= kMinimumPlacements &&
            draw.geometry_->Vertices().size() >= 1 + (kMinimumVertexWork - 1) / count) {
            try {
                if (const auto geometry = Resolve(draw.geometry_, draw.Morph())) {
                    // No pass ordering, draw ranges, material state or instance slot IDs change.
                    for (auto& packet : draws.subspan(first, count)) {
                        packet.geometry_ = geometry;
                        packet.pose_.reset();
                    }
                }
            } catch (const std::bad_alloc&) {
                // The original GPU pose needs no additional geometry allocation.
            }
        }
        first = end;
    }
}

/**
 * @brief Share device-cache identity across cameras and frames until the budget evicts a pose.
 * @param source Immutable geometry containing the authored index and Morph streams.
 * @param records Pose key compared in exact packed order.
 * @return Retained raster substitute, or null when it cannot preserve native behavior.
 */
std::shared_ptr<const Geometry> SharedMorphGeometry::Resolve(
    const std::shared_ptr<const Geometry>& source,
    std::span<const glm::uvec4>            records) {
    const auto cached = std::ranges::find_if(entries_, [&](const Entry& entry) {
        return !entry.source_.owner_before(source) && !source.owner_before(entry.source_) &&
               std::ranges::equal(entry.records_, records);
    });
    if (cached != entries_.end()) {
        entries_.splice(entries_.begin(), entries_, cached);
        return cached->geometry_;
    }

    const auto payload = source->Vertices().size_bytes() + source->Indices().size_bytes() +
                         source->Colors().size_bytes() + source->SecondaryUvs().size_bytes();
    if (payload > kCacheBytes - records.size_bytes()) {
        return {};
    }
    auto       geometry = BakeMeshMorph(*source, records);
    const auto bytes    = records.size_bytes() + (geometry ? payload : 0);
    while (entries_.size() >= kCacheEntries || bytes_ + bytes > kCacheBytes) {
        bytes_ -= entries_.back().bytes_;
        entries_.pop_back();
    }
    entries_.push_front({
        source, {records.begin(), records.end()},
         geometry, bytes
    });
    bytes_ += bytes;
    return geometry;
}

}  // namespace XOS::Nerion::Detail
