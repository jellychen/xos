/**
 * @file lit-draw-cache.h
 * @brief Reuse packed forward material settings within one frame preparation or render pass.
 */

#ifndef NXR_ADAPTER_LIT_DRAW_CACHE_H
#define NXR_ADAPTER_LIT_DRAW_CACHE_H

#include "lit-draw.h"
#include "material-data-cache.h"

#include <memory>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Keep the last matching material payload while updating the current placement.
 * @details Use one cache within a fixed frame draw list. The cached material holds borrowed
 * texture references, so it must be discarded before the frame releases its draws.
 */
class LitDrawCache final {
public:

    /**
     * @brief Prepare native parameters for a draw in the current frame.
     * @param draw Packet owning the immutable material, geometry and any per-draw flags.
     * @return Mutable view of the current parameters until the next call.
     */
    [[nodiscard]] LitDraw& Prepare(const Draw& draw) {
        if (previous_ && settings_ && previous_->material_.Shares(draw.material_) &&
            previous_->geometry_ == draw.geometry_ &&
            previous_->cube_target_ == draw.cube_target_ &&
            previous_->environment_background_ == draw.environment_background_ &&
            previous_->background_blurriness_ == draw.background_blurriness_ &&
            previous_->world_emitter_ == draw.world_emitter_) {
            // Matching geometry preserves UV layers, topology, edge treatment and face policy.
            // Translating a placement leaves its normal and local glass thickness intact.
            settings_->UpdatePlacement(draw, !SameMatrixBasis(previous_->model_, draw.model_));
        } else {
            settings_.emplace(draw);
            data_texture_.reset();
        }
        previous_ = &draw;
        return *settings_;
    }

    /**
     * @brief Resolve the packed extension texture once for the current material.
     * @param textures Resource cache shared by the native passes of this renderer.
     * @pre Prepare() selected the current draw, and all accesses use the same resource cache.
     * @return Immutable combined atlas or direct data texture. Empty when no extra maps are used.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>& DataTexture(MaterialDataCache& textures) {
        if (!data_texture_) {
            data_texture_ = textures.Get(settings_->material_data_);
        }
        return *data_texture_;
    }

private:

    /**
     * @brief Borrowed source packet used to validate material and model reuse.
     */
    const Draw* previous_{};

    /**
     * @brief Native material payload and the current draw-local rows.
     */
    std::optional<LitDraw> settings_;

    /**
     * @brief Resolved extension data, with an engaged empty pointer for materials without maps.
     */
    std::optional<std::shared_ptr<const Texture>> data_texture_;
};

}  // namespace XOS::Nerion::Detail
#endif
