/**
 * @file nmea.h
 * @brief Decodes position fixes from external NMEA 0183 receivers.
 */

#ifndef XOS_LOCATION_NMEA_H
#define XOS_LOCATION_NMEA_H

#include "position.h"

#include <string_view>

namespace XOS::Location {

/**
 * @brief Parse one checksummed RMC, GGA, GNS, or GLL sentence.
 * @param sentence Complete ASCII NMEA sentence with optional trailing CR and LF.
 * @param receivedAt Reception time used to date sentences that report only UTC time of day.
 * @return Satellite fix, INVALID_DATA for malformed input, PROVIDER_UNAVAILABLE for a no-fix
 *         report, or UNSUPPORTED for an unrelated sentence.
 */
[[nodiscard]] PositionResult ParseNmeaPosition(
    std::string_view                      sentence,
    std::chrono::system_clock::time_point receivedAt = std::chrono::system_clock::now()) noexcept;

}  // namespace XOS::Location

#endif  // XOS_LOCATION_NMEA_H
