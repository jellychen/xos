/**
 * @file shadow-atlas-cache.cc
 * @brief Reuses light-space depth when the complete rigid caster list is unchanged.
 */

#include "shadow-atlas-cache.h"

#include "frame.h"
#include "shadow-draw.h"

#include <cstring>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Compare the atlas layout, light projections and all surviving rigid caster draws.
 * @param frame Compiled frame retaining each caster and its immutable geometry.
 * @param plan Ordered depth draws and their light-face membership.
 * @return True when the saved inputs describe the candidate's depth rasterization exactly.
 */
bool ShadowAtlasCache::MatchOrRemember(const Frame& frame, const ShadowPlan& plan) {
    return MatchOrRemember(frame.draws_, plan);
}

/**
 * @brief Compare rigid caster geometry and light transforms across submissions.
 * @param draws Borrowed draw packets in the order used by the shadow plan.
 * @param plan Ordered caster indices and tile transforms.
 * @return True only when the last submitted depth image is still valid.
 */
bool ShadowAtlasCache::MatchOrRemember(std::span<const Draw> draws, const ShadowPlan& plan) {
    /*
     * Exact comparisons retain silhouettes that move by less than a texel.
     */
    const auto projections = std::span{plan.uniforms_.transforms_}.first(plan.faces_);
    const auto casterCount = plan.casters_.size();
    // A filter change can resize a cascade viewport even if its projection is unchanged.
    bool sameInsets = cascade_faces_ == plan.cascade_faces_;
    auto remaining  = plan.cascade_faces_;
    while (remaining) {
        const auto face  = std::countr_zero(remaining);
        const auto inset = plan.uniforms_.cascades_[face].w;
        sameInsets       = sameInsets && insets_[face] == inset;
        insets_[face]    = inset;
        remaining &= remaining - 1;
    }
    cascade_faces_ = plan.cascade_faces_;
    const bool sameLayout =
        sameInsets && faces_ != 0 && faces_ == plan.faces_ && tile_size_ == plan.tile_size_ &&
        casters_.size() == casterCount &&
        std::memcmp(transforms_.data(), projections.data(), projections.size_bytes()) == 0;
    bool matches = sameLayout;

    // Overwrite the reusable storage on misses. An exception or ineligible caster must leave
    // the atlas invalid, since a later pass may write a different set of depth inputs.
    faces_ = 0;
    for (std::size_t index = 0; index < casterCount; ++index) {
        const auto& draw = draws[plan.casters_[index]];
        // Deformation, line coverage and view-dependent clipping need the native path. Check
        // mask and displacement using the same policy as the depth passes across all backends.
        if (draw.Topology() != PrimitiveTopology::TRIANGLES || draw.pose_ || plan.Clipping(index)) {
            Invalidate();
            return false;
        }
        const ShadowDraw caster{draw};
        if (caster.alpha_mask_ || caster.displacement_map_) {
            Invalidate();
            return false;
        }

        // Grow only for eligible casters. A plan with many animated or masked objects often
        // fails the check before requiring any storage.
        const auto faces = plan.caster_faces_.empty() ? plan.AllFaces() : plan.caster_faces_[index];
        auto&      saved = index < casters_.size() ? casters_[index] : casters_.emplace_back();
        // Preserve every equal entry, including its weak reference. Geometry ownership
        // and the address both matter because shared_ptr can alias distinct geometry objects.
        if (saved.geometry_ == draw.geometry_.get() && !saved.owner_.owner_before(draw.geometry_) &&
            !draw.geometry_.owner_before(saved.owner_) && saved.range_ == draw.range_ &&
            saved.side_ == caster.side_ && saved.faces_ == faces &&
            std::memcmp(&saved.model_, &draw.model_, sizeof(Matrix)) == 0) {
            continue;
        }
        matches = false;
        saved   = {
            draw.geometry_.get(), draw.geometry_, draw.model_, draw.range_, caster.side_, faces};
    }

    // Lighting bias, penumbra, shadow intensity and camera raster size affect sampling only.
    casters_.resize(casterCount);
    if (!sameLayout) {
        std::memcpy(transforms_.data(), projections.data(), projections.size_bytes());
        tile_size_ = plan.tile_size_;
    }
    faces_ = plan.faces_;
    return matches;
}

/**
 * @brief Forget which draws produced the atlas while retaining vector storage for the next plan.
 */
void ShadowAtlasCache::Invalidate() noexcept {
    faces_ = 0;
    casters_.clear();
}

}  // namespace XOS::Nerion::Detail
