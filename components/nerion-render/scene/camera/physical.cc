/**
 * @file physical.cc
 * @brief Resolve thin-lens sampling and photographic exposure.
 */

#include "physical.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Validate a physical magnitude before updating camera state.
 * @param value Length, f-number, duration or sensitivity.
 * @return Whether the value is finite and strictly positive.
 */
bool IsPositive(float value) noexcept {
    return value > 0 && std::isfinite(value);
}

}

/**
 * @brief Set the sensor before converting focal length into a projection.
 * @param focalLength Lens focal length in millimetres.
 * @param sensorWidth Sensor width in millimetres.
 * @param sensorHeight Sensor height in millimetres.
 * @param nearPlane Front depth limit in metres.
 * @param farPlane Back depth limit in metres.
 * @throws std::invalid_argument For invalid optics or depth limits.
 */
PhysicalCamera::PhysicalCamera(
    float focalLength,
    float sensorWidth,
    float sensorHeight,
    float nearPlane,
    float farPlane)
    : PerspectiveCamera(50, 1.f, nearPlane, farPlane) {
    SetSensorSize(sensorWidth, sensorHeight);
    SetFocalLength(focalLength);
}

/**
 * @brief Validate the replacement projection before touching the live camera.
 * @param width Sensor width in millimetres.
 * @param height Sensor height in millimetres.
 * @throws std::invalid_argument For invalid sensor dimensions or field of view.
 */
void PhysicalCamera::SetSensorSize(float width, float height) {
    if (!IsPositive(width) || !IsPositive(height) || !IsPositive(width / height)) {
        throw std::invalid_argument("Invalid sensor dimensions");
    }
    const auto        gauge = std::max(width, height);
    PerspectiveCamera projection{50, width / height, NearPlane(), FarPlane()};
    projection.SetFilmGauge(gauge);
    projection.SetFocalLength(FocalLength());
    SetAspectRatio(width / height);
    SetFilmGauge(gauge);
    SetFov(projection.Fov());
}

/**
 * @brief Set the entrance pupil relative to the focal length.
 * @param fStop Positive f-number.
 * @throws std::invalid_argument For an unusable aperture.
 */
void PhysicalCamera::SetAperture(float fStop) {
    if (!IsPositive(fStop)) {
        throw std::invalid_argument("Invalid aperture");
    }
    f_stop_ = fStop;
}

/**
 * @brief Locate the focal plane perpendicular to the optical axis.
 * @param metres Positive axial distance in world units.
 * @throws std::invalid_argument For a plane at or behind the lens or at infinity.
 */
void PhysicalCamera::SetFocusDistance(float metres) {
    if (!IsPositive(metres)) {
        throw std::invalid_argument("Invalid focus distance");
    }
    focus_ = metres;
}

/**
 * @brief Enable the photographic display gain without changing the linear buffer.
 * @param seconds Shutter duration.
 * @param iso Sensor sensitivity.
 * @param referenceEv Scene EV100 for unit gain.
 * @throws std::invalid_argument For invalid exposure settings.
 */
void PhysicalCamera::SetExposure(float seconds, float iso, float referenceEv) {
    if (!IsPositive(seconds) || !IsPositive(iso) || !std::isfinite(referenceEv)) {
        throw std::invalid_argument("Invalid exposure");
    }
    shutter_      = seconds;
    iso_          = iso;
    reference_ev_ = referenceEv;
}

/**
 * @brief Evaluate the exposure equation in log space to avoid intermediate overflow.
 * @return Exposure in stops normalized to ISO 100.
 */
float PhysicalCamera::Ev100() const noexcept {
    return 2 * std::log2(f_stop_) - std::log2(shutter_) + std::log2(100.f) - std::log2(iso_);
}

/**
 * @brief Resolve the display transform for this exposure.
 * @return Signed gain in stops.
 */
float PhysicalCamera::ExposureStops() const noexcept {
    return reference_ev_ ? *reference_ev_ - Ev100() : 0;
}

/**
 * @brief Convert focal length from millimetres to pupil radius in metres.
 * @param aspect Active viewport aspect.
 * @return Radius and focus distance.
 */
glm::vec2 PhysicalCamera::Lens(float aspect) const {
    return {FocalLength(aspect) * 0.0005f / f_stop_, focus_};
}

}
