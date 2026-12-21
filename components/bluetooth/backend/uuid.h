/**
 * @file uuid.h
 * @brief Declares the UUID canonicalizer used by public and native interfaces.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_UUID_H
#define XOS_IO_BLUETOOTH_BACKEND_UUID_H

#include <string>
#include <string_view>

namespace XOS::Bluetooth::Detail {

/**
 * @brief Converts a short or full Bluetooth UUID to canonical form.
 * @param uuid A 4-, 8- or 36-character case-insensitive UUID.
 * @return Lowercase 128-bit UUID or an empty string for malformed input.
 */
[[nodiscard]] std::string NormalizeUuid(std::string_view uuid);

}  // namespace XOS::Bluetooth::Detail

#endif  // XOS_IO_BLUETOOTH_BACKEND_UUID_H
