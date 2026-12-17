/**
 * @file environment-state.cc
 * @brief Reject stale diffuse, reflection and progressive samples after an IBL edit.
 */

#include "environment-state.h"
#include "../../scene/scene.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Ignore edits to inactive maps so they do not restart an unrelated accumulation.
 * @param scene Current scene whose environment parameters are sampled.
 * @param includeSky Include camera-visible radiance for final color history.
 * @return Map identities, rotations and intensities used by this pass.
 */
EnvironmentState EnvironmentState::Capture(const Scene& scene, bool includeSky) noexcept {
    EnvironmentState state;
    if (scene.environment_) {
        state.light_        = scene.environment_;
        state.illumination_ = scene.EnvironmentRotation();
        state.radiance_[0]  = scene.environment_intensity_;
        state.shadows_      = scene.shadows_enabled_ && scene.environment_shadows_enabled_ &&
                              scene.IsHighQualityRenderingEnabled();

        /*
         * A changed capture volume redirects specular rays even if its atlas did not change.
         */
        if (const auto& box = scene.GetEnvironmentBox()) {
            const auto& low    = box->minimum_;
            const auto& high   = box->maximum_;
            const auto& origin = box->capture_position_;
            state.box_ = {low.x_, low.y_, low.z_, high.x_, high.y_, high.z_,
                          origin.x_, origin.y_, origin.z_};
        }
    }

    /*
     * Sky edits affect final color history without restarting the lighting passes.
     */
    if (includeSky && scene.background_environment_) {
        state.sky_         = scene.background_environment_;
        state.background_  = scene.BackgroundRotation();
        state.radiance_[1] = scene.background_intensity_;
        state.radiance_[2] = scene.background_blurriness_;
    }
    return state;
}

/**
 * @brief Compare the control blocks without locking or retaining the old panoramas.
 * @param other Captured inputs from the previous frame.
 * @return True when both maps and the orientation of each active map match.
 */
bool EnvironmentState::operator==(const EnvironmentState& other) const noexcept {
    return illumination_ == other.illumination_ && background_ == other.background_ &&
           radiance_ == other.radiance_ && box_ == other.box_ && shadows_ == other.shadows_ &&
           !light_.owner_before(other.light_) && !other.light_.owner_before(light_) &&
           !sky_.owner_before(other.sky_) && !other.sky_.owner_before(sky_);
}

}  // namespace XOS::Nerion::Detail
