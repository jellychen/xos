/**
 * @file conversion.h
 * @brief Shares sensor unit and attitude conversions among native backends.
 */

#ifndef XOS_SENSORS_BACKEND_CONVERSION_H
#define XOS_SENSORS_BACKEND_CONVERSION_H

#include "../reading.h"

#include <numbers>

namespace XOS::Sensors::Detail {

/**
 * @brief Standard gravitational acceleration in meters per second squared.
 */
inline constexpr double kStandardGravity = 9.80665;

/**
 * @brief Multiplier from radians to degrees.
 */
inline constexpr double kDegrees = 180.0 / std::numbers::pi;

/**
 * @brief Maps an attitude quaternion onto intrinsic Z-X-Y Euler angles.
 * @param x Quaternion X component.
 * @param y Quaternion Y component.
 * @param z Quaternion Z component.
 * @param w Quaternion scalar component.
 * @return Rotation in degrees, or a nonfinite angle for a degenerate quaternion.
 */
[[nodiscard]] Vector RotationFromQuaternion(double x, double y, double z, double w) noexcept;

/**
 * @brief Converts a device-relative gravity vector to pitch and roll.
 * @param gravity Acceleration vector at a stationary device.
 * @return Rotation in degrees with no external azimuth reference.
 */
[[nodiscard]] Vector RotationFromGravity(Vector gravity) noexcept;

/**
 * @brief Classifies orientation from the dominant axis of a gravity vector.
 * @param gravity Device-relative acceleration in meters per second squared.
 * @return A stable orientation or UNDEFINED.
 */
[[nodiscard]] Orientation OrientationFromGravity(Vector gravity) noexcept;

/**
 * @brief Classifies illuminance into broad ambient light levels.
 * @param lux Nonnegative illuminance in lux.
 * @return The corresponding ambient light level.
 */
[[nodiscard]] LightLevel ClassifyLight(double lux) noexcept;

}  // namespace XOS::Sensors::Detail

#endif
