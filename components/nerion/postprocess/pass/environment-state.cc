/**
 * @file environment-state.cc
 * @brief Reject stale diffuse, reflection and progressive samples after an IBL edit.
 */

#include "environment-state.h"
#include "../../scene/scene.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Ignore edits to inactive maps so they do not restart an unrelated accumulation.
 */
EnvironmentState EnvironmentState::Capture(const Scene& scene, bool includeSky) noexcept {
    EnvironmentState state;
    if (scene.environment_) {
        const auto angles   = scene.EnvironmentRotation();
        state.light_        = scene.environment_;
        state.illumination_ = {angles.x_, angles.y_, angles.z_, scene.environment_intensity_};
        state.shadows_      = scene.shadows_enabled_ && scene.environment_shadows_enabled_ &&
                              scene.IsHighQualityRenderingEnabled();
        if (const auto& box = scene.GetEnvironmentBox()) {
            const auto& low    = box->minimum_;
            const auto& high   = box->maximum_;
            const auto& origin = box->capture_position_;
            state.box_ = {low.x_, low.y_, low.z_, high.x_, high.y_, high.z_,
                          origin.x_, origin.y_, origin.z_};
        }
    }
    if (includeSky && scene.background_environment_) {
        const auto angles = scene.BackgroundRotation();
        state.sky_        = scene.background_environment_;
        state.background_ = {angles.x_, angles.y_, angles.z_, scene.background_intensity_,
                             scene.background_blurriness_};
    }
    return state;
}

/**
 * @brief Compare the control blocks without locking or retaining the old panoramas.
 */
bool EnvironmentState::operator==(const EnvironmentState& other) const noexcept {
    return illumination_ == other.illumination_ && background_ == other.background_ &&
           box_ == other.box_ && shadows_ == other.shadows_ &&
           !light_.owner_before(other.light_) && !other.light_.owner_before(light_) &&
           !sky_.owner_before(other.sky_) && !other.sky_.owner_before(sky_);
}

}  // namespace XOS::Nerion::Detail
