/**
 * @file stereo.cc
 * @brief Resolve a mounted camera once and offset its eyes in world units.
 */

#include "stereo.h"
#include "axes.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Preserve the default common layer and enable one eye-specific layer per camera.
 */
StereoCamera::StereoCamera()
    : left_(std::make_shared<PerspectiveCamera>()), right_(std::make_shared<PerspectiveCamera>()) {
    left_->layers_.Enable(1);
    right_->layers_.Enable(2);
}

/**
 * @brief Preserve parallel viewing axes so the stereo pair has no toe-in distortion.
 * @param camera Source lens and world pose.
 * @param viewAspect Full viewport aspect when the lens follows its View.
 * @throws std::invalid_argument If either projection would be invalid.
 */
void StereoCamera::Update(const PerspectiveCamera& camera, float viewAspect) {
    const float aspect = camera.AspectRatio().value_or(viewAspect) * aspect_;
    if (!std::isfinite(eye_sep_) || eye_sep_ < 0 || !std::isfinite(aspect_) || aspect_ <= 0 ||
        !std::isfinite(camera.focus_) || camera.focus_ <= 0) {
        throw std::invalid_argument("Invalid stereo separation, aspect or focus");
    }
    const auto      pose    = camera.Pose();
    const auto      axes    = Detail::CameraAxes(pose);
    const auto&     forward = axes[2];
    const auto&     up      = axes[1];
    const glm::vec3 origin{pose.eye_.x_, pose.eye_.y_, pose.eye_.z_};
    const auto      eye = [&](float offset) {
        PerspectiveCamera result{camera.Fov(), camera.NearPlane(), camera.FarPlane(), aspect};
        result.SetZoom(camera.Zoom());
        result.focus_ = camera.focus_;
        /*
         * FilmOffset / FilmWidth gives the horizontal shift per unit of depth.
         * Cancel the eye displacement exactly at the focus plane.
         */
        result.SetFilmOffset(-offset * result.FilmWidth() / camera.focus_);
        const auto p = origin + offset * axes[0];
        result.position_.Set(p.x, p.y, p.z);
        result.up_.Set(up.x, up.y, up.z);
        result.LookAt(p.x + forward.x, p.y + forward.y, p.z + forward.z);
        static_cast<void>(Detail::CameraAxes(result.Pose()));
        return result;
    };
    /*
     * Compute and validate both eyes before changing any retained views. Each
     * eye keeps its own mask, name and user data when the lens is refreshed.
     */
    auto       left     = eye(-0.5f * eye_sep_);
    auto       rightEye = eye(0.5f * eye_sep_);
    const auto publish  = [](PerspectiveCamera& target, PerspectiveCamera& source) {
        source.layers_ = target.layers_;
        /*
         * Camera has a virtual destructor and may use copy assignment.
         * Keep arbitrary user payloads out of that copy, including throwing types.
         */
        auto name         = std::move(target.name_);
        auto data         = std::move(target.user_data_);
        target            = std::move(source);
        target.name_      = std::move(name);
        target.user_data_ = std::move(data);
    };
    publish(*left_, left);
    publish(*right_, rightEye);
}

/**
 * @brief Retain both eye cameras in two adjacent child views.
 * @param scene Shared scene.
 * @param size Full logical resolution.
 * @return Group with one view per eye.
 * @throws std::invalid_argument When either viewport would be empty.
 */
std::shared_ptr<ArrayCamera> StereoCamera::CreateView(
    const std::shared_ptr<const Scene>& scene,
    PixelSize                           size) const {
    if (size.width_ < 2 || size.height_ < 1) {
        throw std::invalid_argument("Stereo output requires two nonempty viewports");
    }
    auto        group  = std::make_shared<ArrayCamera>(scene);
    const float left   = static_cast<float>(size.width_ / 2);
    const float right  = static_cast<float>(size.width_ - size.width_ / 2);
    const float height = static_cast<float>(size.height_);
    group->AddCamera(left_, {0, 0, left, height});
    group->AddCamera(right_, {left, 0, right, height});
    return group;
}

}  // namespace XOS::Nerion
