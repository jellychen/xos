/**
 * @file uuid.cc
 * @brief Normalizes Bluetooth short UUIDs and validates full UUIDs.
 */

#include "uuid.h"

namespace XOS::Bluetooth::Detail {

/**
 * @brief Converts a Bluetooth UUID to its lowercase 128-bit representation.
 * @param uuid Compact Bluetooth UUID or dashed 128-bit UUID.
 * @return Canonical UUID or empty on invalid input.
 */
std::string NormalizeUuid(std::string_view uuid) {
    // The compact forms use the Bluetooth base UUID with a 16- or 32-bit prefix.
    if (uuid.size() != 4 && uuid.size() != 8 && uuid.size() != 36) {
        return {};
    }
    std::string normalized;
    normalized.reserve(36);
    if (uuid.size() == 4) {
        normalized = "0000";
    }
    for (std::size_t index = 0; index < uuid.size(); ++index) {
        const char digit = uuid[index];
        const bool separator =
            uuid.size() == 36 && (index == 8 || index == 13 || index == 18 || index == 23);
        if (separator) {
            if (digit != '-') {
                return {};
            }
        } else if (!((digit >= '0' && digit <= '9') || (digit >= 'a' && digit <= 'f') ||
                     (digit >= 'A' && digit <= 'F'))) {
            return {};
        }
        normalized.push_back(digit >= 'A' && digit <= 'F' ? digit + ('a' - 'A') : digit);
    }
    if (uuid.size() != 36) {
        normalized += "-0000-1000-8000-00805f9b34fb";
    }
    return normalized;
}

}  // namespace XOS::Bluetooth::Detail
