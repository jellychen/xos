/**
 * @file firmware.cc
 * @brief Decodes Windows raw SMBIOS records.
 */

#include "../../identity.h"

#include <algorithm>

namespace XOS::HardwareCode {
namespace Detail {
/**
 * @brief Bounds every formatted record and skips its double-NUL string set.
 * @param raw Windows firmware buffer including the version and table size.
 * @return System UUID in network order or no value for an unusable table.
 */
std::optional<Identifier> ParseFirmware(std::span<const std::uint8_t> raw) noexcept {
    if (raw.size() < 8) {
        return {};
    }

    /*
     * Windows stores the payload length in little-endian order.
     */
    const auto length = raw[4] | (raw[5] << 8) | (raw[6] << 16) | (std::uint32_t{raw[7]} << 24);
    if (length != raw.size() - 8) {
        return {};
    }

    /*
     * SMBIOS 2.6 specified little-endian encoding for the first three UUID fields.
     */
    const bool reverse = raw[1] > 2 || (raw[1] == 2 && raw[2] >= 6);
    auto       table   = raw.subspan(8);
    while (table.size() >= 4 && table[0] != 127) {
        /*
         * Reject short headers and truncated formatted sections before slicing.
         */
        const auto size = table[1];
        if (size < 4 || size > table.size()) {
            return {};
        }
        if (table[0] == 1) {
            if (size < 24) {
                return {};
            }

            /*
             * Copy only the UUID, excluding firmware strings and peripheral data.
             */
            Identifier id;
            std::copy_n(table.begin() + 8, 16, id.begin());
            if (reverse) {
                std::reverse(id.begin(), id.begin() + 4);
                std::reverse(id.begin() + 4, id.begin() + 6);
                std::reverse(id.begin() + 6, id.begin() + 8);
            }
            return id;
        }
        table = table.subspan(size);
        while (table.size() >= 2 && (table[0] != 0 || table[1] != 0)) {
            table = table.subspan(1);
        }
        if (table.size() < 2) {
            return {};
        }
        table = table.subspan(2);
    }
    return {};
}

}
}
