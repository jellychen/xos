/**
 * @file shadow-instance.h
 * @brief Compact per-atlas-face instance records for opaque shadow casters.
 */

#ifndef NXR_RENDER_ADAPTER_SHADOW_INSTANCE_H
#define NXR_RENDER_ADAPTER_SHADOW_INSTANCE_H

#include "frame.h"
#include "shadow-draw.h"
#include "shadow-plan.h"

#include <array>
#include <bit>
#include <limits>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Depth vertex placement with its range in the current batch's positional Morph records.
 */
struct alignas(16) ShadowInstance {
    /**
     * @brief Local-to-light clip transform, rounded identically to the individual caster path.
     */
    Matrix transform_;

    /**
     * @brief Starting record and count in X and Y. Z and W pad to a native 16-byte vector.
     */
    glm::uvec4 morph_;

    /**
     * @brief Number of placements fitting the smallest depth instance block used by the backends.
     */
    static constexpr std::size_t capacity_ = 48;

    /**
     * @brief Number of positional influences fitting a separate 4 KiB binding.
     */
    static constexpr std::size_t morph_capacity_ = 256;
};

static_assert(
    sizeof(ShadowInstance) == 80 && sizeof(ShadowInstance) * ShadowInstance::capacity_ <= 4096);

/**
 * @brief Find adjacent casters that share the geometry, winding and opaque shadow material.
 * @param frame Draw packets referenced by the shadow plan.
 * @param plan Ordered casters and their light-face clipping records.
 * @param first Starting caster index, within the plan.
 * @param state Shadow state of the starting caster.
 * @return Exclusive run boundary. A single caster uses the individual path.
 */
[[nodiscard]] inline std::size_t ShadowInstanceRunEnd(
    const Frame&      frame,
    const ShadowPlan& plan,
    std::size_t       first,
    const ShadowDraw& state) noexcept {
    const auto& start = frame.draws_[plan.casters_[first]];
    if (start.Topology() != PrimitiveTopology::TRIANGLES || start.Wireframe() ||
        state.alpha_mask_ || state.displacement_map_ || !start.Palette().empty() ||
        plan.Clipping(first)) {
        return first + 1;
    }
    auto end = first + 1;
    // Material identity also preserves the face policy and any alpha coverage requirements.
    for (; end < plan.casters_.size(); ++end) {
        const auto& draw = frame.draws_[plan.casters_[end]];
        if (draw.geometry_ != start.geometry_ || !draw.material_.Shares(start.material_) ||
            draw.range_ != start.range_ || !draw.Palette().empty() || plan.Clipping(end) ||
            (state.side_ != MaterialSide::DOUBLE && !SameMatrixBasis(draw.model_, start.model_) &&
             (glm::determinant(glm::mat3(draw.model_)) < 0) != state.mirrored_)) {
            break;
        }
    }
    return end;
}

/**
 * @brief Pack each atlas face separately while keeping caster order within that face.
 * @param frame Draw packets owning the immutable Morph pose records.
 * @param plan Atlas transforms and the caster's face membership.
 * @param first Inclusive start of a compatible run from ShadowInstanceRunEnd.
 * @param end Exclusive run boundary.
 * @param submit Receives face, placements and active positional influences during each call.
 */
inline void VisitShadowInstanceBatches(
    const Frame&      frame,
    const ShadowPlan& plan,
    std::size_t       first,
    std::size_t       end,
    const auto&       submit) {
    constexpr auto kAbsent = std::numeric_limits<std::uint32_t>::max();
    constexpr auto kTint   = kAbsent - 2;
    std::array<ShadowInstance, ShadowInstance::capacity_>   records;
    std::array<glm::uvec4, ShadowInstance::morph_capacity_> influences;

    // Different faces write disjoint pixels. Submit all placements for one tile together.
    auto faces = plan.AllFaces();
    if (!plan.caster_faces_.empty()) {
        faces = 0;
        for (std::size_t index = first; index < end; ++index) {
            faces |= plan.caster_faces_[index];
        }
    }
    while (faces) {
        const auto face = static_cast<unsigned>(std::countr_zero(faces));
        const auto bit  = ShadowPlan::FaceMask{1} << face;
        faces &= faces - 1;
        std::size_t count  = 0;
        std::size_t active = 0;
        const auto  flush  = [&] {
            if (count) {
                submit(
                    face,
                    std::span<const ShadowInstance>{records}.first(count),
                    std::span<const glm::uvec4>{influences}.first(active));
            }
            count = active = 0;
        };
        for (std::size_t index = first; index < end; ++index) {
            if (!plan.caster_faces_.empty() && !(plan.caster_faces_[index] & bit)) {
                continue;
            }
            const auto& draw  = frame.draws_[plan.casters_[index]];
            const auto  morph = draw.Morph();
            if (count == records.size() || morph.size() > influences.size() - active) {
                flush();
            }
            // Color tint is a tagged record, and only original target positions affect depth.
            // Each pose has at most 128 positional influences, even when it has 257 total records.
            const auto offset = active;
            for (const auto& record : morph) {
                if (record.x != kAbsent && record.z != kTint) {
                    influences[active++] = record;
                }
            }
            records[count++] = {
                plan.uniforms_.transforms_[face] * draw.model_,
                glm::uvec4{offset, active - offset, 0, 0}
            };
        }
        flush();
    }
}

}  // namespace XOS::Nerion::Detail
#endif
