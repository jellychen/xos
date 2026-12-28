/**
 * @file camera.cc
 * @brief Centralize the camera event schema independently of producer and consumers.
 */

#include "camera.h"
#include "basis.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::Sr3d::Detail {

/**
 * @brief Map a radius ratio to its slider position.
 * @return Normalized zoom fraction.
 */
float OrbitPose::Zoom() const noexcept {
    const float  bounded = std::clamp(radius_, kMinRadius, kMaxRadius);
    const double range =
        bounded >= 1 ? std::log(double(kMaxRadius)) : -std::log(double(kMinRadius));
    return static_cast<float>(.5 - .5 * std::log(double(bounded)) / range);
}

/**
 * @brief Keep one hundred percent centered even though the two halves span different decades.
 * @param zoom Normalized slider position.
 * @return Relative camera radius, including the exact endpoints.
 */
float OrbitPose::RadiusAtZoom(float zoom) noexcept {
    if (zoom <= 0) {
        return kMaxRadius;
    }
    if (zoom >= 1) {
        return kMinRadius;
    }
    const double end = zoom < .5f ? kMaxRadius : kMinRadius;
    return static_cast<float>(std::pow(end, std::abs(2. * zoom - 1.)));
}

/**
 * @brief Derive the up tangent analytically so crossing the pole preserves roll.
 * @param pose Angles in degrees in the world frame.
 * @return Unit camera axes in the renderer's coordinate space.
 */
CameraBasis BasisFor(const OrbitPose& pose) noexcept {
    constexpr double kRadians = std::numbers::pi / 180;
    /*
     * Sr3D measures heading from -Y, while spherical azimuth starts at +X.
     * The analytic polar tangent stays defined at both poles. Rotate the
     * tangent pair about the viewing radius for a nonzero camera roll.
     */
    const auto  a  = (pose.heading_ - 90.) * kRadians;
    const auto  b  = pose.polar_ * kRadians;
    const float sa = std::sin(a);
    const float ca = std::cos(a);
    const float sb = std::sin(b);
    const float cb = std::cos(b);
    const float sr = std::sin(pose.roll_ * kRadians);
    const float cr = std::cos(pose.roll_ * kRadians);
    return {
        {-sa * cr - ca * cb * sr,  ca * cr - sa * cb * sr, sb * sr},
        { sa * sr - ca * cb * cr, -ca * sr - sa * cb * cr, sb * cr},
        {                ca * sb,                 sa * sb,      cb}
    };
}

OrbitPose PlaneView(const std::array<float, 3>& normal, const std::array<float, 3>& right) noexcept {
    constexpr float degrees = 180.f / std::numbers::pi_v<float>;
    const auto radial = std::hypot(normal[0], normal[1]);
    OrbitPose pose{radial < 1.e-7f ? 0.f : degrees * std::atan2(normal[0], -normal[1]),
                   degrees * std::atan2(radial, normal[2])};
    const auto basis = BasisFor(pose);
    float x = 0, y = 0;
    for (int i = 0; i < 3; ++i) {
        x += right[i] * basis.right_[i];
        y += right[i] * basis.up_[i];
    }
    pose.roll_ = degrees * std::atan2(y, x);
    return pose;
}

/**
 * @brief Match a signed world axis and toggle the hidden opposite end on a second click.
 * @param pose Current camera orientation and zoom.
 * @param axis Signed X, Y or Z index.
 * @return Cardinal orientation preserving the optical distance.
 */
OrbitPose AxisView(const OrbitPose& pose, int axis) noexcept {
    if (axis == 0 || axis < -3 || axis > 3) {
        return pose;
    }
    const float facing = BasisFor(pose).eye_[std::abs(axis) - 1];
    if ((axis > 0 ? facing : -facing) > .99999f) {
        axis = -axis;
    }
    return DirectionView(pose, axis);
}

/**
 * @brief Preserve the orbit target and radius when resolving a named view.
 * @param pose Current camera state.
 * @param axis Signed X, Y or Z index.
 * @return Requested view with a canonical up direction.
 */
OrbitPose DirectionView(const OrbitPose& pose, int axis) noexcept {
    switch (axis) {
    case 1:  return {90, 90, pose.radius_, pose.target_, 0, axis};
    case -1: return {-90, 90, pose.radius_, pose.target_, 0, axis};
    case 2:  return {180, 90, pose.radius_, pose.target_, 0, axis};
    case -2: return {0, 90, pose.radius_, pose.target_, 0, axis};
    case 3:  return {0, 0, pose.radius_, pose.target_, 0, axis};
    case -3: return {0, 180, pose.radius_, pose.target_, 0, axis};
    default: return pose;
    }
}

/**
 * @brief Store the orientation, target and distance ratio for every view subscriber.
 * @param pose Normalized pose from the document camera.
 */
CameraChanged::CameraChanged(const OrbitPose& pose)
    : data_(Val::Value::Object({
          { "heading_deg",   pose.heading_},
          {   "polar_deg",     pose.polar_},
          {"radius_scale",    pose.radius_},
          {    "target_x", pose.target_[0]},
          {    "target_y", pose.target_[1]},
          {    "target_z", pose.target_[2]},
          {    "roll_deg",      pose.roll_},
          {   "axis_view", pose.axis_view_}
})) {
    data_.SetReadOnly();
}

/**
 * @brief Decode fields created by the private immutable schema.
 * @return Pose in degrees and dimensionless distance units.
 */
OrbitPose CameraChanged::Read() const {
    return {
        data_["heading_deg"]->As<float>().value(),
        data_["polar_deg"]->As<float>().value(),
        data_["radius_scale"]->As<float>().value(),
        {data_["target_x"]->As<float>().value(),
                                               data_["target_y"]->As<float>().value(),
                                               data_["target_z"]->As<float>().value()},
        data_["roll_deg"]->As<float>().value(),
        data_["axis_view"]->As<int>().value()
    };
}

}
