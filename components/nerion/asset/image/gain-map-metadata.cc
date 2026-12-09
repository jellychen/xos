/**
 * @file gain-map-metadata.cc
 * @brief Interprets XMP and ISO gain-map metadata without borrowing unbounded file offsets.
 */

#include "gain-map-metadata.h"

#include <bit>
#include <cmath>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Portable XML whitespace, kept independent of the application's locale.
 */
constexpr std::string_view kWhitespace = " \t\n\r";

/**
 * @brief Strip XML whitespace around a token or sequence.
 * @param text Bounded text inside the application segment.
 * @return Trimmed text, borrowing the same segment.
 */
std::string_view Trim(std::string_view text) {
    const auto first = text.find_first_not_of(kWhitespace);
    return first == text.npos ? std::string_view{}
                              : text.substr(first, text.find_last_not_of(kWhitespace) - first + 1);
}

/**
 * @brief Extract an XMP property written as a quoted attribute or an RDF property element.
 * @param packet XMP text using the documented hdrgm namespace prefix.
 * @param name Unqualified property name.
 * @return Borrowed property contents, or no value when omitted.
 */
std::optional<std::string_view> XmpProperty(std::string_view packet, std::string_view name) {
    const auto property = std::string("hdrgm:").append(name);
    auto       search   = std::size_t{};
    while ((search = packet.find(property, search)) != packet.npos) {
        // Require a property boundary so a similarly named tag cannot supply this value.
        const char before = search == 0 ? '\0' : packet[search - 1];
        search += property.size();
        auto tail = Trim(packet.substr(search));
        if (before == '<' && tail.starts_with('>')) {
            tail.remove_prefix(1);
            const auto closing = tail.find(std::string("</").append(property).append(">"));
            if (closing != tail.npos) {
                return Trim(tail.substr(0, closing));
            }
            throw std::invalid_argument("Unclosed Ultra HDR XMP property");
        }
        if (kWhitespace.find(before) != kWhitespace.npos && tail.starts_with('=')) {
            tail = Trim(tail.substr(1));
            if (tail.starts_with('"') || tail.starts_with('\'')) {
                const auto closing = tail.find(tail.front(), 1);
                if (closing != tail.npos) {
                    return Trim(tail.substr(1, closing - 1));
                }
            }
            throw std::invalid_argument("Invalid Ultra HDR XMP attribute");
        }
    }
    return std::nullopt;
}

/**
 * @brief Parse one complete decimal metadata field independently of the application locale.
 * @param text Nonempty numeric token with any surrounding XML whitespace removed.
 * @return Finite double-precision field value.
 */
double ReadDecimal(std::string_view text) {
    // A classic-locale stream works on C++20 mobile libraries without floating-point from_chars.
    std::istringstream stream{std::string{text}};
    stream.imbue(std::locale::classic());
    double value{};
    if (!(stream >> std::noskipws >> value) || !stream.eof() || !std::isfinite(value)) {
        throw std::invalid_argument("Invalid numeric value in Ultra HDR XMP");
    }
    return value;
}

/**
 * @brief Read a single XMP value or a sequence of one or three RGB values.
 * @param packet Secondary JPEG's XMP packet.
 * @param name Unqualified property name.
 * @param fallback Default for an omitted property, or empty when required.
 * @return RGB parameters with a scalar broadcast to every channel.
 */
std::array<double, 3> ReadChannels(
    std::string_view      packet,
    std::string_view      name,
    std::optional<double> fallback = std::nullopt) {
    const auto property = XmpProperty(packet, name);
    if (!property) {
        if (fallback) {
            return {*fallback, *fallback, *fallback};
        }
        throw std::invalid_argument(std::string("Missing Ultra HDR XMP property ").append(name));
    }
    constexpr std::string_view kSequence = "<rdf:Seq>";
    constexpr std::string_view kEnd      = "</rdf:Seq>";
    constexpr std::string_view kItem     = "<rdf:li>";
    constexpr std::string_view kItemEnd  = "</rdf:li>";
    if (!property->starts_with(kSequence)) {
        const double value = ReadDecimal(*property);
        return {value, value, value};
    }
    auto                  remaining = Trim(property->substr(kSequence.size()));
    std::array<double, 3> channels{};
    std::size_t           count{};
    // Only the RDF sequence of real values is interpreted. XML entities are not expanded.
    while (remaining.starts_with(kItem) && count < channels.size()) {
        remaining.remove_prefix(kItem.size());
        const auto end = remaining.find(kItemEnd);
        if (end == remaining.npos) {
            throw std::invalid_argument("Unclosed Ultra HDR XMP sequence item");
        }
        channels[count++] = ReadDecimal(Trim(remaining.substr(0, end)));
        remaining         = Trim(remaining.substr(end + kItemEnd.size()));
    }
    if (remaining != kEnd || (count != 1 && count != channels.size())) {
        throw std::invalid_argument("Ultra HDR XMP sequences require one or three values");
    }
    if (count == 1) {
        channels.fill(channels.front());
    }
    return channels;
}

/**
 * @brief Read a scalar property that determines how much of the gain map is visible.
 * @param packet Secondary JPEG's XMP packet.
 * @param name Unqualified property name.
 * @param fallback Default for an omitted property, or empty when required.
 * @return Display boost in log2 units.
 */
double
ReadHeadroom(std::string_view packet, std::string_view name, std::optional<double> fallback) {
    if (const auto property = XmpProperty(packet, name)) {
        return ReadDecimal(*property);
    }
    if (!fallback) {
        throw std::invalid_argument(std::string("Missing Ultra HDR XMP property ").append(name));
    }
    return *fallback;
}

/**
 * @brief Verify physical constraints shared by XMP and ISO metadata.
 * @param values Decoded reconstruction parameters.
 */
void Validate(const GainMapMetadata& values) {
    if (values.base_headroom_ < 0 || values.alternate_headroom_ <= values.base_headroom_) {
        throw std::invalid_argument("Invalid Ultra HDR headroom range");
    }
    // A negative offset or nonpositive gamma makes the reconstruction undefined or nonphysical.
    constexpr double kLargestOffset = std::numeric_limits<float>::max();
    for (std::size_t channel = 0; channel < values.minimum_.size(); ++channel) {
        if (values.minimum_[channel] > values.maximum_[channel] || values.gamma_[channel] <= 0 ||
            values.base_offset_[channel] < 0 || values.base_offset_[channel] > kLargestOffset ||
            values.alternate_offset_[channel] < 0 ||
            values.alternate_offset_[channel] > kLargestOffset) {
            throw std::invalid_argument("Invalid Ultra HDR gain-map channel parameters");
        }
    }
}

/**
 * @brief Consume a bounded big-endian integer from the binary descriptor.
 * @param packet Remaining binary descriptor, advanced by the size of the field.
 * @param count Number of bytes in the integer, up to four.
 * @return Unsigned integer payload in native byte order.
 */
std::uint32_t ReadBigEndian(std::span<const std::uint8_t>& packet, std::size_t count) {
    if (packet.size() < count) {
        throw std::invalid_argument("Truncated Ultra HDR ISO descriptor");
    }
    std::uint32_t value{};
    // Shift only the accumulated unsigned bits so signed wire fields are safe to read as well.
    for (const auto byte : packet.first(count)) {
        value = (value << 8) | byte;
    }
    packet = packet.subspan(count);
    return value;
}

}  // namespace

/**
 * @brief Read the Adobe XMP gain parameters carried alongside the gain JPEG.
 * @param packet XMP metadata text using the hdrgm and RDF prefixes.
 * @param threeDefaults Enable the defaults used by the r187 XMP reference implementation.
 * @return Validated fields for SDR-to-HDR reconstruction.
 */
GainMapMetadata ReadXmpGainMap(std::string_view packet, bool threeDefaults) {
    if (XmpProperty(packet, "Version") != "1.0") {
        throw std::invalid_argument("Expected Ultra HDR XMP gain-map version 1.0");
    }
    if (const auto rendition = XmpProperty(packet, "BaseRenditionIsHDR");
        rendition && *rendition != "False" && *rendition != "false") {
        throw std::invalid_argument("Ultra HDR requires an SDR base rendition");
    }
    // The reference loader uses zero offsets for omitted attributes. The format defaults to 1/64.
    const auto            requiredDefault = threeDefaults ? std::optional{1.0} : std::nullopt;
    const auto            offsetDefault   = threeDefaults ? 0.0 : 1.0 / 64.0;
    const GainMapMetadata result{
        ReadChannels(packet, "GainMapMin", 0.0),
        ReadChannels(packet, "GainMapMax", requiredDefault),
        ReadChannels(packet, "Gamma", 1.0),
        ReadChannels(packet, "OffsetSDR", offsetDefault),
        ReadChannels(packet, "OffsetHDR", offsetDefault),
        ReadHeadroom(packet, "HDRCapacityMin", 0.0),
        ReadHeadroom(packet, "HDRCapacityMax", requiredDefault)};
    Validate(result);
    return result;
}

/**
 * @brief Interpret the ISO rational numbers, including the common denominator encoding.
 * @param packet Binary application segment after the ISO identifier.
 * @return Validated reconstruction parameters in the base SDR color space.
 */
GainMapMetadata ReadIsoGainMap(std::span<const std::uint8_t> packet) {
    const auto minimumVersion = ReadBigEndian(packet, 2);
    static_cast<void>(ReadBigEndian(packet, 2));  // Writer version can be newer than the reader.
    const auto flags = ReadBigEndian(packet, 1);
    if (minimumVersion != 0 || (flags & 0x04) != 0 || (flags & 0x40) == 0) {
        throw std::invalid_argument("Unsupported Ultra HDR ISO version, base image or color space");
    }

    const bool common      = (flags & 0x08) != 0;
    const auto denominator = common ? ReadBigEndian(packet, 4) : 0;
    const auto read        = [&](bool signedNumerator) {
        const auto bits    = ReadBigEndian(packet, 4);
        const auto divisor = common ? denominator : ReadBigEndian(packet, 4);
        if (divisor == 0) {
            throw std::invalid_argument("Ultra HDR ISO denominator is zero");
        }
        const double numerator =
            signedNumerator ? double(std::bit_cast<std::int32_t>(bits)) : double(bits);
        return numerator / divisor;
    };

    GainMapMetadata result{};
    result.base_headroom_      = read(false);
    result.alternate_headroom_ = read(false);
    const auto channelCount    = (flags & 0x80) != 0 ? 3u : 1u;
    // Each channel's five rationals are contiguous. Mono descriptors share them across RGB.
    for (unsigned i = 0; i < channelCount; ++i) {
        result.minimum_[i]          = read(true);
        result.maximum_[i]          = read(true);
        result.gamma_[i]            = read(false);
        result.base_offset_[i]      = read(true);
        result.alternate_offset_[i] = read(true);
    }
    if (channelCount == 1) {
        result.minimum_.fill(result.minimum_.front());
        result.maximum_.fill(result.maximum_.front());
        result.gamma_.fill(result.gamma_.front());
        result.base_offset_.fill(result.base_offset_.front());
        result.alternate_offset_.fill(result.alternate_offset_.front());
    }
    Validate(result);
    return result;
}

}  // namespace XOS::Nerion::Detail
