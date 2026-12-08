/**
 * @file position.h
 * @brief Defines a fix and the result of acquiring one.
 */

#ifndef XOS_LOCATION_POSITION_H
#define XOS_LOCATION_POSITION_H

#include "error.h"

#include "common/types/result.h"

#include <chrono>
#include <optional>

namespace XOS::Location {

/**
 * @brief Identifies the location source when the provider discloses it.
 */
enum class PositionSource {
    /**
     * @brief The fix comes from a satellite navigation receiver.
     */
    SATELLITE,
    /**
     * @brief The fix comes from network positioning, such as Wi-Fi or cell towers.
     */
    NETWORK,
    /**
     * @brief The provider uses a fused or undisclosed positioning source.
     */
    UNKNOWN,
};

/**
 * @brief WGS 84 position with optional measurements reported by the provider.
 */
struct Position {
    /**
     * @brief Latitude in degrees north, between -90 and 90.
     */
    double latitude_ = 0;

    /**
     * @brief Longitude in degrees east, between -180 and 180.
     */
    double longitude_ = 0;

    /**
     * @brief Altitude in meters with the reference surface chosen by the source.
     */
    std::optional<double> altitude_meters_;

    /**
     * @brief Estimated horizontal and vertical uncertainty in meters, when available.
     */
    std::optional<double> horizontal_accuracy_meters_;
    std::optional<double> vertical_accuracy_meters_;

    /**
     * @brief Ground speed in meters per second and course clockwise from true north.
     */
    std::optional<double> speed_meters_per_second_;
    std::optional<double> course_degrees_;

    /**
     * @brief Timestamp of the fix as a UTC instant.
     */
    std::chrono::system_clock::time_point timestamp_{};

    /**
     * @brief Positioning source when identified.
     */
    PositionSource source_ = PositionSource::UNKNOWN;
};

/**
 * @brief Owns a position or a typed failure.
 */
using PositionResult = Common::Result<Position, Error>;

/**
 * @brief Validate the mandatory geographic coordinates.
 * @param position Fix to inspect.
 * @return True when latitude and longitude are finite and within WGS 84 bounds.
 */
[[nodiscard]] bool IsValidPosition(const Position& position) noexcept;

}  // namespace XOS::Location

#endif  // XOS_LOCATION_POSITION_H
