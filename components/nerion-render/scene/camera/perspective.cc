/**
 * @file perspective.cc
 * @brief Validates the perspective camera's projection parameters.
 */

#include "perspective.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion {

namespace {

/**
 * @brief Convert a full angle in degrees to a half-angle in radians.
 */
constexpr double kRadiansPerHalfDegree = std::numbers::pi_v<double> / 360.0;

}  // namespace

/**
 * @brief Validate the camera parameters before any projection matrix uses them.
 * @param fov Vertical camera field of view.
 * @param aspect Optional fixed width-to-height ratio.
 * @param nearPlane Distance to the near clip plane.
 * @param farPlane Distance to the far clip plane.
 */
PerspectiveCamera::PerspectiveCamera(
    float                fov,
    std::optional<float> aspect,
    float                nearPlane,
    float                farPlane)
    : Camera(nearPlane, farPlane, false) {
    SetFov(fov);
    SetAspectRatio(aspect);
}

/**
 * @copydoc PerspectiveCamera::SetFov
 */
void PerspectiveCamera::SetFov(float fov) {
    if (!(fov > 0 && fov < 180)) {
        throw std::invalid_argument("Invalid perspective camera projection");
    }
    fov_ = fov;
}

/**
 * @copydoc PerspectiveCamera::SetFocalLength
 */
void PerspectiveCamera::SetFocalLength(float focalLength, float viewAspect) {
    if (!(focalLength > 0) || !std::isfinite(focalLength)) {
        throw std::invalid_argument("Perspective camera focal length must be finite and positive");
    }
    const double halfAngle = std::atan2(double(FilmHeight(viewAspect)), 2.0 * focalLength);
    SetFov(static_cast<float>(halfAngle / kRadiansPerHalfDegree));
}

/**
 * @copydoc PerspectiveCamera::FocalLength
 */
float PerspectiveCamera::FocalLength(float viewAspect) const {
    return static_cast<float>(
        0.5 * FilmHeight(viewAspect) / std::tan(fov_ * kRadiansPerHalfDegree));
}

/**
 * @copydoc PerspectiveCamera::EffectiveFov
 */
float PerspectiveCamera::EffectiveFov() const noexcept {
    return static_cast<float>(
        std::atan(std::tan(fov_ * kRadiansPerHalfDegree) / Zoom()) / kRadiansPerHalfDegree);
}

/**
 * @copydoc PerspectiveCamera::ResolveLensAspect
 */
float PerspectiveCamera::ResolveLensAspect(float viewAspect) const {
    const float aspect = aspect_.value_or(viewAspect);
    if (!(aspect > 0) || !std::isfinite(aspect)) {
        throw std::invalid_argument("Perspective camera View aspect must be finite and positive");
    }
    return aspect;
}

/**
 * @brief Select a fixed aspect or the current View's aspect.
 * @param aspect Optional positive finite width-to-height ratio.
 * @throws std::invalid_argument If the ratio cannot define a valid frustum.
 */
void PerspectiveCamera::SetAspectRatio(std::optional<float> aspect) {
    if (aspect && (!(*aspect > 0) || !std::isfinite(*aspect))) {
        throw std::invalid_argument("Invalid perspective camera aspect ratio");
    }
    aspect_ = aspect;
}

/**
 * @brief Apply a crop and adopt the aspect of the uncropped image.
 * @param fullWidth Width of the complete image in pixels.
 * @param fullHeight Height of the complete image in pixels.
 * @param x Horizontal tile origin measured from the left edge.
 * @param y Vertical tile origin measured from the top edge.
 * @param width Tile width in pixels.
 * @param height Tile height in pixels.
 * @throws std::invalid_argument If the bounds or resulting lens aspect are invalid.
 */
void PerspectiveCamera::SetViewOffset(
    double fullWidth,
    double fullHeight,
    double x,
    double y,
    double width,
    double height) {
    // Validate the aspect before changing either the current crop or the lens.
    const double aspect = fullWidth / fullHeight;
    if (!(aspect >= std::numeric_limits<float>::min() &&
          aspect <= std::numeric_limits<float>::max())) {
        throw std::invalid_argument("Invalid perspective camera full-image aspect ratio");
    }
    Camera::SetViewOffset(fullWidth, fullHeight, x, y, width, height);
    aspect_ = static_cast<float>(aspect);
}

/**
 * @brief Update the film dimension used to normalize a horizontal lens shift.
 * @param gauge Positive size along the film's larger axis.
 * @throws std::invalid_argument If the gauge is nonfinite or nonpositive.
 */
void PerspectiveCamera::SetFilmGauge(float gauge) {
    if (!(gauge > 0) || !std::isfinite(gauge)) {
        throw std::invalid_argument("Perspective camera film gauge must be finite and positive");
    }
    film_gauge_ = gauge;
}

/**
 * @copydoc PerspectiveCamera::FilmWidth
 */
float PerspectiveCamera::FilmWidth(float viewAspect) const {
    return film_gauge_ * std::min(1.0f, ResolveLensAspect(viewAspect));
}

/**
 * @copydoc PerspectiveCamera::FilmHeight
 */
float PerspectiveCamera::FilmHeight(float viewAspect) const {
    return film_gauge_ / std::max(1.0f, ResolveLensAspect(viewAspect));
}

/**
 * @brief Update the signed horizontal offset applied to the full frustum.
 * @param offset Finite displacement in the units of the film gauge.
 * @throws std::invalid_argument If the displacement is nonfinite.
 */
void PerspectiveCamera::SetFilmOffset(float offset) {
    if (!std::isfinite(offset)) {
        throw std::invalid_argument("Perspective camera film offset must be finite");
    }
    film_offset_ = offset;
}

/**
 * @brief Compute near-plane bounds for a full image or tile without changing the camera pose.
 * @param aspect Viewport width divided by height.
 * @return Left, right, bottom and top bounds of the near plane.
 */
std::array<float, 4> PerspectiveCamera::Bounds(float aspect) const noexcept {
    // Compute the zoomed extents using the full image's aspect before applying any crop.
    const float top = NearPlane() * std::tan(fov_ * (std::numbers::pi_v<float> / 360.0f)) / Zoom();
    const float resolved = aspect_.value_or(aspect);
    const float right    = top * resolved;

    // Portrait framing uses only the horizontal fraction of the film gate.
    const double shift = film_offset_ == 0 ? 0
                                           : double(NearPlane()) * film_offset_ /
                                                 (double(film_gauge_) * std::min(1.0f, resolved));
    return CropViewBounds({shift - right, shift + right, -top, top});
}

/**
 * @copydoc PerspectiveCamera::ViewBounds
 */
std::array<float, 4> PerspectiveCamera::ViewBounds(float distance, float viewAspect) const {
    if (!(distance >= 0) || !std::isfinite(distance)) {
        throw std::invalid_argument(
            "Perspective camera view distance must be finite and nonnegative");
    }
    auto bounds = Bounds(ResolveLensAspect(viewAspect));
    // Every view-plane corner lies on the ray through its corresponding near-plane corner.
    const double scale = double(distance) / NearPlane();
    for (auto& edge : bounds) {
        edge = static_cast<float>(edge * scale);
    }
    return bounds;
}

/**
 * @copydoc PerspectiveCamera::ViewSize
 */
Vec2 PerspectiveCamera::ViewSize(float distance, float viewAspect) const {
    const auto [left, right, bottom, top] = ViewBounds(distance, viewAspect);
    return {right - left, top - bottom};
}

}  // namespace XOS::Nerion
