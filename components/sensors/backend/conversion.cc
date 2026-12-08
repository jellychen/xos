/**
 * @file conversion.cc
 * @brief Implements platform-independent sensor conversions.
 */

#include "conversion.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::Sensors::Detail {

/**
 * @brief Extracts intrinsic Z-X-Y angles after normalizing the quaternion.
 * @param x Quaternion X component.
 * @param y Quaternion Y component.
 * @param z Quaternion Z component.
 * @param w Quaternion scalar component.
 * @return Rotation in degrees, or NaN in X for an invalid quaternion.
 */
Vector RotationFromQuaternion(double x, double y, double z, double w) noexcept {
    const double length = std::hypot(std::hypot(x, y), std::hypot(z, w));
    if (length < 1e-9 || !std::isfinite(length)) {
        return {std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0};
    }
    x /= length;
    y /= length;
    z /= length;
    w /= length;

    // At gimbal lock the final Y rotation shares the initial Z axis.
    const double sine  = std::clamp(2.0 * (y * z + x * w), -1.0, 1.0);
    const double pitch = std::asin(sine) * kDegrees;
    if (std::abs(sine) >= 1.0 - 1e-12) {
        return {
            pitch, 0.0, std::atan2(2.0 * (x * y + z * w), 1.0 - 2.0 * (y * y + z * z)) * kDegrees};
    }

    return {
        pitch,
        std::atan2(2.0 * (y * w - x * z), 1.0 - 2.0 * (x * x + y * y)) * kDegrees,
        std::atan2(2.0 * (z * w - x * y), 1.0 - 2.0 * (x * x + z * z)) * kDegrees};
}

/**
 * @brief Calculates attitude in the absence of a heading reference.
 * @param gravity Device-relative gravity vector.
 * @return Pitch and roll in degrees, with Z set to zero.
 */
Vector RotationFromGravity(Vector gravity) noexcept {
    const double horizontal = std::hypot(gravity.x_, gravity.z_);
    const double pitch      = std::atan2(gravity.y_, horizontal) * kDegrees;
    const double roll = horizontal > 1e-9 ? std::atan2(-gravity.x_, gravity.z_) * kDegrees : 0.0;
    return {pitch, roll, 0.0};
}

/**
 * @brief Finds the edge or face that is almost vertical relative to gravity.
 * @param gravity Acceleration in device axes.
 * @return Orientation or UNDEFINED when the direction is ambiguous.
 */
Orientation OrientationFromGravity(Vector gravity) noexcept {
    const double length = std::hypot(gravity.x_, gravity.y_, gravity.z_);
    if (!std::isfinite(length) || length < kStandardGravity / 2.0) {
        return Orientation::UNDEFINED;
    }

    // Require one axis to dominate before switching to its orientation.
    const double threshold = length * 0.75;
    if (std::abs(gravity.x_) >= threshold) {
        return gravity.x_ > 0.0 ? Orientation::RIGHT_UP : Orientation::LEFT_UP;
    }
    if (std::abs(gravity.y_) >= threshold) {
        return gravity.y_ > 0.0 ? Orientation::TOP_UP : Orientation::TOP_DOWN;
    }
    if (std::abs(gravity.z_) >= threshold) {
        return gravity.z_ > 0.0 ? Orientation::FACE_UP : Orientation::FACE_DOWN;
    }
    return Orientation::UNDEFINED;
}

/**
 * @brief Assigns a qualitative light level to an illuminance reading.
 * @param lux Illuminance in lux.
 * @return Brightness class from DARK to SUNNY.
 */
LightLevel ClassifyLight(double lux) noexcept {
    // The cutoffs reflect indoor and outdoor lighting bands.
    if (lux < 10.0) {
        return LightLevel::DARK;
    }
    if (lux < 80.0) {
        return LightLevel::TWILIGHT;
    }
    if (lux < 400.0) {
        return LightLevel::LIGHT;
    }
    if (lux < 2500.0) {
        return LightLevel::BRIGHT;
    }
    return LightLevel::SUNNY;
}

}  // namespace XOS::Sensors::Detail
