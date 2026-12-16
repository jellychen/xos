/**
 * @file identity.cc
 * @brief Reads stable hardware and installation identities without launching processes.
 */

#include "identity.h"

#include <charconv>

namespace XOS::HardwareCode::Detail {

/**
 * @brief Converts UUID text without locale-dependent parsing.
 * @param text Borrowed compact or dashed identifier.
 * @return Parsed bytes or no value on unexpected syntax.
 */
std::optional<Identifier> ParseId(std::string_view text) noexcept {
    if (text.size() != 32 && text.size() != 36) {
        return {};
    }

    /*
     * Consume two digits per output byte and require separators at field boundaries.
     */
    const bool dashed = text.size() == 36;
    Identifier id{};
    for (std::size_t index = 0; index < id.size(); ++index) {
        if (dashed && (index == 4 || index == 6 || index == 8 || index == 10)) {
            if (text.front() != '-') {
                return {};
            }
            text.remove_prefix(1);
        }

        /*
         * Require a complete pair even when the first digit is valid.
         */
        const auto end = text.data() + 2;
        if (std::from_chars(text.data(), end, id[index], 16).ptr != end) {
            return {};
        }
        text.remove_prefix(2);
    }
    return id;
}

}
