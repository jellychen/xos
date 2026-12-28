/**
 * @file lit-draw-cache.h
 * @brief Reuse packed forward material settings within one frame preparation or render pass.
 */

#ifndef NXR_RENDER_ADAPTER_LIT_DRAW_CACHE_H
#define NXR_RENDER_ADAPTER_LIT_DRAW_CACHE_H

#include "lit-draw.h"
#include "../svm/closure-set.h"
#include "../svm/forward/closure-lookup.h"
#include "../svm/forward/closure-table.h"
#include "material-data-cache.h"

#include <memory>
#include <optional>
#include <stdexcept>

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
     * @param programs Whether this backend binds programs in a separate storage buffer.
     * @throws std::domain_error When a requested program cannot run on this backend.
     * @throws std::length_error When a closure table exceeds the texture budget.
     * @return Mutable view of the current parameters until the next call.
     */
    [[nodiscard]] LitDraw& Prepare(const Draw& draw, bool programs = false) {
        if (previous_ && settings_ && previous_->material_.Shares(draw.material_) &&
            previous_->geometry_ == draw.geometry_ &&
            previous_->cube_target_ == draw.cube_target_ &&
            previous_->environment_background_ == draw.environment_background_ &&
            previous_->background_filter_ == draw.background_filter_ &&
            previous_->world_emitter_ == draw.world_emitter_) {
            // Matching geometry preserves UV layers, topology, edge treatment and face policy.
            // Translating a placement leaves its normal and local glass thickness intact.
            settings_->UpdatePlacement(draw, !SameMatrixBasis(previous_->model_, draw.model_));
        } else {
            settings_.emplace(draw);
            data_texture_.reset();
            const auto* standard = draw.Material().Standard();
            if (standard && UsesClosureLookup(*standard)) {
                /*
                 * Preserve the authored map flags. The shared table is a
                 * lighting resource and does not require a mesh UV set.
                 */
                settings_->specular_color_slot_ = &ClosureLookup();
            }
            if (standard && !programs) {
                if (standard->closures_) {
                    const auto& images = standard->closures_->ForwardImages();
                    for (std::size_t slot = 0; slot < images.size(); ++slot) {
                        settings_->maps_[slot] = &images[slot];
                    }
                    settings_->parameters_[LitDraw::angular_offset_] = {
                        float(standard->closures_->leaves_.size()), 0, 0, kForwardClosureList};
                } else if (standard->view_response_ && standard->view_response_->HasPrograms()) {
                    if (!standard->view_response_->forward_image_ || standard->ao_map_) {
                        throw std::domain_error(
                            "Forward programs require the ambient occlusion slot");
                    }
                    settings_->maps_[4] = &standard->view_response_->forward_image_;
                    settings_->parameters_[LitDraw::angular_offset_].w = kForwardSingleProgram;
                }
            }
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
