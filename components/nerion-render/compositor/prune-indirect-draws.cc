/**
 * @file prune-indirect-draws.cc
 * @brief Omit camera-invisible geometry after recording the world-space light integral.
 */

#include "prune-indirect-draws.h"
#include "../adapter/raster-instance.h"
#include "../scene/object-3d.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <span>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Half-open range of retained packets in the original frame order.
 */
using CameraRange = std::pair<std::size_t, std::size_t>;

/**
 * @brief Borrow an authored box only when it encloses the positions read by the camera shader.
 * @param draw First packet in an opaque rigid run or an independent draw.
 * @return Local triangle bounds, or null for a user-disabled or unproven test.
 */
const GeometryBounds* StaticCameraBounds(const Draw& draw) noexcept {
    if (!draw.object_ || !draw.object_->frustum_culled_ || draw.environment_background_ ||
        draw.reflector_ || draw.pose_ || draw.Topology() != PrimitiveTopology::TRIANGLES) {
        // Skin, Morph, line and point expansion can escape a static triangle box.
        return nullptr;
    }
    const auto* surface = draw.Material().Surface();
    const auto& bounds  = draw.geometry_->LocalBounds();
    return bounds && !(surface && surface->displacement_map_) ? &*bounds : nullptr;
}

/**
 * @brief Remap caster indices while copying only the omitted packets still needed by light passes.
 * @param draws Frame draw storage before compaction.
 * @param first Absolute offset of the old opaque prefix.
 * @param opaqueEnd Exclusive end of the old opaque prefix.
 * @param retained Original intervals that keep their camera packets.
 * @param removed Number of camera packets excluded.
 * @param shadows Shadow plan whose per-caster face and clipping records stay in original order.
 * @return Standalone casters to append after moving the existing frame suffix.
 */
std::vector<Draw> RelocateCasters(
    const std::vector<Draw>&     draws,
    std::size_t                  first,
    std::size_t                  opaqueEnd,
    std::span<const CameraRange> retained,
    std::size_t                  removed,
    ShadowPlan&                  shadows) {
    constexpr auto           kOmitted = std::numeric_limits<std::size_t>::max();
    std::vector<Draw>        standalone;
    std::vector<std::size_t> indices(opaqueEnd - first, kOmitted);
    auto                     next = first;
    for (const auto& [begin, end] : retained) {
        std::iota(indices.begin() + (begin - first), indices.begin() + (end - first), next);
        next += end - begin;
    }

    const auto standaloneStart = draws.size() - removed;
    for (auto& caster : shadows.casters_) {
        if (caster >= opaqueEnd) {
            // The entire suffix moves as a unit, including camera material override casters.
            caster -= removed;
        } else if (caster >= first) {
            const auto updated = indices[caster - first];
            if (updated == kOmitted) {
                auto& packet = standalone.emplace_back(draws[caster]);
                // The light uses the same model, palette and material. Only camera metadata
                // depended on neighboring packets in the original opaque prefix.
                packet.rigid_instance_run_ = 0;
                caster                     = standaloneStart + standalone.size() - 1;
            } else {
                caster = updated;
            }
        }
    }
    shadows.standalone_first_ -= removed;
    shadows.standalone_count_ += standalone.size();
    return standalone;
}

}  // namespace

/**
 * @brief Remove guarded offscreen triangles from the camera while preserving the shadow queue.
 * @param draws Current frame draw storage.
 * @param first Absolute offset of the current scene.
 * @param opaqueEnd Absolute boundary before transmission and transparent packets.
 * @param frustum Guarded camera volume used by the centered and sampled draws.
 * @param shadows Mutable atlas plan, if present.
 * @return Removed packet count in the scene's opaque prefix.
 */
std::size_t PruneIndirectDraws(
    std::vector<Draw>&   draws,
    std::size_t          first,
    std::size_t          opaqueEnd,
    const CameraFrustum& frustum,
    ShadowPlan*          shadows) {
    std::vector<CameraRange> retained;
    auto                     firstKept = first;
    std::size_t              removed   = 0;
    for (auto start = first; start < opaqueEnd;) {
        const auto  count  = RigidInstanceAdvance(draws[start], opaqueEnd - start);
        const auto  end    = start + count;
        const auto* bounds = StaticCameraBounds(draws[start]);
        if (bounds) {
            // Certified placements share the geometry and entire model basis. Cache the
            // support terms once and use the actual translated model for each test.
            const auto basis =
                count > 1 ? std::optional{frustum.PrepareBoxBasis(*bounds, draws[start].model_)}
                          : std::nullopt;
            auto piece = start;
            for (auto index = start; index < end; ++index) {
                const auto& model = draws[index].model_;
                const bool  outside =
                    basis ? frustum.Excludes(*basis, model[3]) : frustum.Excludes(*bounds, model);
                if (!outside) {
                    continue;
                }
                if (index != firstKept) {
                    // Record a range only after finding a gap. Fully visible scenes allocate
                    // no range storage and keep their original packets and batch certificates.
                    retained.emplace_back(firstKept, index);
                }
                if (index != piece) {
                    draws[piece].rigid_instance_run_ = static_cast<unsigned>(index - piece);
                }
                piece = firstKept = index + 1;
                ++removed;
            }
            if (piece != start && piece < end) {
                draws[piece].rigid_instance_run_ = static_cast<unsigned>(end - piece);
            }
        }
        start = end;
    }
    if (!removed) {
        return 0;
    }
    if (firstKept < opaqueEnd) {
        retained.emplace_back(firstKept, opaqueEnd);
    }

    // Copy caster payloads before moving ranges, which can overwrite an excluded draw's slot.
    auto standalone  = shadows
                           ? RelocateCasters(draws, first, opaqueEnd, retained, removed, *shadows)
                           : std::vector<Draw>{};
    auto destination = first;
    for (const auto& [begin, end] : retained) {
        if (destination != begin) {
            std::move(draws.begin() + begin, draws.begin() + end, draws.begin() + destination);
        }
        destination += end - begin;
    }
    std::move(draws.begin() + opaqueEnd, draws.end(), draws.begin() + destination);
    draws.resize(draws.size() - removed);
    draws.insert(
        draws.end(),
        std::make_move_iterator(standalone.begin()),
        std::make_move_iterator(standalone.end()));
    return removed;
}

}  // namespace XOS::Nerion::Detail
