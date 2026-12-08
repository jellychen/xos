/**
 * @file message.cc
 * @brief Parses a bounded SSDP search response without performing network requests.
 */

#include "message.h"
#include "core/url.h"
#include "protocol/http/fields.h"

#include "common/strings/ascii.h"
#include <charconv>
#include <stdexcept>

namespace Net::Detail {
namespace {

using XOS::Common::EqualsIgnoreAsciiCase;
using XOS::Common::TrimAsciiWhitespace;

/**
 * @brief Parse the optional max-age directive from a comma-separated Cache-Control value.
 * @param value Borrowed Cache-Control field value.
 * @return Advertised lifetime, or an empty value if absent or invalid.
 */
std::optional<std::chrono::seconds> MaxAge(std::string_view value) {
    using namespace std::chrono;
    while (!value.empty()) {
        const auto comma  = value.find(',');
        const auto part   = TrimAsciiWhitespace(value.substr(0, comma));
        const auto equals = part.find('=');
        if (equals != part.npos &&
            EqualsIgnoreAsciiCase(TrimAsciiWhitespace(part.substr(0, equals)), "max-age")) {
            auto secondsText = TrimAsciiWhitespace(part.substr(equals + 1));
            if (secondsText.size() >= 2 && secondsText.starts_with('"') &&
                secondsText.ends_with('"')) {
                secondsText.remove_prefix(1);
                secondsText.remove_suffix(1);
            }
            std::uint32_t number      = 0;
            const auto    end         = secondsText.data() + secondsText.size();
            const auto [after, error] = std::from_chars(secondsText.data(), end, number);
            if (error == std::errc{} && after == end) {
                return seconds(number);
            }
            return std::nullopt;
        }
        if (comma == value.npos) {
            break;
        }
        value.remove_prefix(comma + 1);
    }
    return std::nullopt;
}

}  // namespace

/**
 * @brief Read the required SSDP response fields without following the advertised URL.
 * @param wire Complete UDP datagram, bounded before header parsing.
 * @param target Search target of the active discovery.
 * @return Owned matching response if its status, framing and required fields are valid.
 */
std::optional<SsdpDevice> ParseSsdpReply(std::string_view wire, std::string_view target) {
    if (wire.size() > kMaxSsdpReply || !wire.ends_with("\r\n\r\n")) {
        return std::nullopt;
    }
    const auto statusEnd = wire.find("\r\n");
    const auto status    = wire.substr(0, statusEnd);
    if ((!status.starts_with("HTTP/1.1 200") && !status.starts_with("HTTP/1.0 200")) ||
        (status.size() > 12 && status[12] != ' ')) {
        return std::nullopt;
    }
    wire.remove_prefix(statusEnd + 2);

    std::string_view usn;
    std::string_view service;
    std::string_view location;
    std::string_view server;
    std::string_view lifetime;
    while (wire != "\r\n") {
        const auto end = wire.find("\r\n");
        if (end == wire.npos || end == 0) {
            return std::nullopt;
        }
        const auto field = wire.substr(0, end);
        wire.remove_prefix(end + 2);

        const auto colon = field.find(':');
        if (colon == field.npos) {
            return std::nullopt;
        }
        const auto name  = field.substr(0, colon);
        const auto value = TrimAsciiWhitespace(field.substr(colon + 1));
        try {
            ValidateHeader(name, field.substr(colon + 1));
        } catch (const std::invalid_argument&) {
            return std::nullopt;
        }

        auto* destination = EqualsIgnoreAsciiCase(name, "USN")             ? &usn
                            : EqualsIgnoreAsciiCase(name, "ST")            ? &service
                            : EqualsIgnoreAsciiCase(name, "LOCATION")      ? &location
                            : EqualsIgnoreAsciiCase(name, "SERVER")        ? &server
                            : EqualsIgnoreAsciiCase(name, "CACHE-CONTROL") ? &lifetime
                                                                           : nullptr;
        if (destination != nullptr) {
            if (!destination->empty() || value.empty()) {
                return std::nullopt;
            }
            *destination = value;
        }
    }

    if (!usn.starts_with("uuid:") || usn.size() == 5 || service.empty() || location.empty() ||
        (target != "ssdp:all" && target != service)) {
        return std::nullopt;
    }
    try {
        const Url description(location);
        if (description.Scheme() != "http" && description.Scheme() != "https") {
            return std::nullopt;
        }
    } catch (const std::invalid_argument&) {
        return std::nullopt;
    }
    return SsdpDevice{
        std::string(usn),
        std::string(service),
        std::string(location),
        std::string(server),
        MaxAge(lifetime)};
}

}  // namespace Net::Detail
