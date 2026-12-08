/**
 * @file position.cc
 * @brief Validates geographic coordinates.
 */

#include "position.h"

#include <cmath>

namespace XOS::Location {

/**
 * @brief Validate the latitude and longitude independently of optional measurements.
 * @param position Fix to inspect.
 * @return True for finite coordinates in the WGS 84 domain.
 */
bool IsValidPosition(const Position& position) noexcept {
    return std::isfinite(position.latitude_) && std::isfinite(position.longitude_) &&
           std::abs(position.latitude_) <= 90 && std::abs(position.longitude_) <= 180;
}

}  // namespace XOS::Location
