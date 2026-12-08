/**
 * @file nmea.cc
 * @brief Decodes WGS 84 position and time from NMEA 0183 fix sentences.
 */

#include "nmea.h"

#include <array>
#include <charconv>
#include <cmath>

namespace XOS::Location {
namespace {

using namespace std::chrono;

/**
 * @brief Parse a full numeric field regardless of the user's locale.
 * @tparam Number Integer field type.
 * @param text Exact field text.
 * @return Parsed value or an empty optional.
 */
template <class Number>
std::optional<Number> ReadNumber(std::string_view text) noexcept {
    if (text.empty()) {
        return std::nullopt;
    }
    Number value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

/**
 * @brief Parse a signed NMEA decimal without locale or floating-point charconv dependencies.
 * @param text Field text containing digits and an optional decimal point and sign.
 * @return Parsed finite value or an empty optional.
 */
std::optional<double> ReadDecimal(std::string_view text) noexcept {
    const bool negative = text.starts_with('-');
    if (negative || text.starts_with('+')) {
        text.remove_prefix(1);
    }
    double value    = 0;
    double scale    = 1;
    bool   fraction = false;
    bool   hasDigit = false;
    for (char character : text) {
        if (character == '.' && !fraction) {
            fraction = true;
        } else if (character >= '0' && character <= '9') {
            const auto digit = character - '0';
            hasDigit         = true;
            if (fraction) {
                scale *= 0.1;
                value += digit * scale;
            } else {
                value = value * 10 + digit;
            }
        } else {
            return std::nullopt;
        }
    }
    if (!hasDigit || !std::isfinite(value)) {
        return std::nullopt;
    }
    return negative ? -value : value;
}

/**
 * @brief Decode degree-minute coordinates for one axis.
 * @param text Unsigned coordinates with two latitude or three longitude degree digits.
 * @param hemisphere N/S for latitude or E/W for longitude.
 * @param latitude True for the latitude axis.
 * @return Signed decimal degrees or an empty optional.
 */
std::optional<double>
ReadCoordinate(std::string_view text, std::string_view hemisphere, bool latitude) noexcept {
    const std::size_t digits = latitude ? 2 : 3;
    const auto        whole  = text.find('.');
    if (text.size() < digits + 2 ||
        (whole == std::string_view::npos ? text.size() : whole) != digits + 2 ||
        text.find_first_not_of("0123456789.") != std::string_view::npos) {
        return std::nullopt;
    }
    const auto degrees = ReadNumber<unsigned>(text.substr(0, digits));
    const auto minutes = ReadDecimal(text.substr(digits));
    if (!degrees || !minutes || *minutes < 0 || *minutes >= 60) {
        return std::nullopt;
    }

    const unsigned limit = latitude ? 90 : 180;
    if (*degrees > limit || (*degrees == limit && *minutes > 0)) {
        return std::nullopt;
    }
    const double value = *degrees + *minutes / 60;
    if (hemisphere == (latitude ? "S" : "W")) {
        return -value;
    }
    if (hemisphere == (latitude ? "N" : "E")) {
        return value;
    }
    return std::nullopt;
}

/**
 * @brief Convert a UTC day and time of day without overflowing the system clock.
 * @param utcDay Day containing the fix.
 * @param offset Microseconds after midnight on that day.
 * @return Representable time or an empty optional.
 */
std::optional<system_clock::time_point> ComposeTimestamp(
    sys_days     utcDay,
    microseconds offset) noexcept {
    using Duration = system_clock::duration;

    // A leap second may roll into the next day. Use an anchor toward the epoch so
    // converting the day itself cannot overflow at the negative edge of the clock.
    utcDay += floor<days>(offset);
    offset %= days(1);
    if (utcDay.time_since_epoch().count() < 0 && offset.count() > 0) {
        utcDay += days(1);
        offset -= days(1);
    }
    if (utcDay < ceil<days>(system_clock::time_point::min()) ||
        utcDay > floor<days>(system_clock::time_point::max())) {
        return std::nullopt;
    }

    const auto base  = time_point_cast<Duration>(utcDay);
    const auto delta = duration_cast<Duration>(offset);
    if ((delta.count() > 0 && base.time_since_epoch() > Duration::max() - delta) ||
        (delta.count() < 0 && base.time_since_epoch() < Duration::min() - delta)) {
        return std::nullopt;
    }
    return base + delta;
}

/**
 * @brief Decode a UTC time and pair it with the received or explicitly supplied date.
 * @param time NMEA hhmmss field with optional fractional seconds.
 * @param date Optional NMEA ddmmyy field from an RMC sentence.
 * @param receivedAt Receiver ingestion time used to resolve midnight rollover.
 * @return Absolute UTC time or an empty optional for an invalid date or time.
 */
std::optional<system_clock::time_point> ReadTimestamp(
    std::string_view         time,
    std::string_view         date,
    system_clock::time_point receivedAt) noexcept {
    const auto whole = time.find('.');
    if (time.size() < 6 || (whole == std::string_view::npos ? time.size() : whole) != 6 ||
        time.find_first_not_of("0123456789.") != std::string_view::npos) {
        return std::nullopt;
    }
    const auto hour   = ReadNumber<unsigned>(time.substr(0, 2));
    const auto minute = ReadNumber<unsigned>(time.substr(2, 2));
    const auto second = ReadNumber<unsigned>(time.substr(4, 2));
    if (!hour || !minute || !second || *hour >= 24 || *minute >= 60 || *second > 60 ||
        (*second == 60 && (*hour != 23 || *minute != 59))) {
        return std::nullopt;
    }

    // Decode decimal microseconds exactly so whole fixes from different sentences align.
    microseconds subseconds{};
    if (whole != std::string_view::npos) {
        const auto digits   = time.substr(whole + 1, 6);
        const auto fraction = ReadNumber<unsigned>(digits);
        if (!fraction || time.find('.', whole + 1) != std::string_view::npos) {
            return std::nullopt;
        }
        subseconds = microseconds(*fraction);
        for (auto width = digits.size(); width < 6; ++width) {
            subseconds *= 10;
        }
    }
    const auto timeOfDay = hours(*hour) + minutes(*minute) + seconds(*second) + subseconds;
    auto       utcDay    = floor<days>(receivedAt);
    if (date.empty()) {
        // Compare offsets within a day to avoid overflowing near the system clock limits.
        auto receivedTimeOfDay = receivedAt.time_since_epoch() % days(1);
        if (receivedTimeOfDay.count() < 0) {
            receivedTimeOfDay += days(1);
        }
        const auto difference = timeOfDay - receivedTimeOfDay;
        if (difference > hours(12)) {
            utcDay -= days(1);
        } else if (difference < -hours(12)) {
            utcDay += days(1);
        }
    } else {
        if (date.size() != 6 || date.find_first_not_of("0123456789") != std::string_view::npos) {
            return std::nullopt;
        }
        const auto           dayOfMonth  = ReadNumber<unsigned>(date.substr(0, 2));
        const auto           monthOfYear = ReadNumber<unsigned>(date.substr(2, 2));
        const auto           shortYear   = ReadNumber<int>(date.substr(4, 2));
        const year_month_day fullDate{
            year((*shortYear >= 80 ? 1900 : 2000) + *shortYear),
            month(*monthOfYear),
            day(*dayOfMonth)};
        if (!fullDate.ok()) {
            return std::nullopt;
        }
        utcDay = sys_days(fullDate);
    }
    return ComposeTimestamp(utcDay, timeOfDay);
}

/**
 * @brief Strip transport endings, validate the checksum, and split the payload into fields.
 * @param sentence Raw NMEA sentence.
 * @param fields Output field views borrowed from the sentence.
 * @return Number of fields, or zero if framing or the checksum is invalid.
 */
std::size_t SplitSentence(
    std::string_view                  sentence,
    std::array<std::string_view, 32>& fields) noexcept {
    while (!sentence.empty() && (sentence.back() == '\r' || sentence.back() == '\n')) {
        sentence.remove_suffix(1);
    }
    if (sentence.size() < 9 || sentence.size() > 256 || sentence.front() != '$' ||
        sentence[sentence.size() - 3] != '*') {
        return 0;
    }

    const auto suffix       = sentence.substr(sentence.size() - 2);
    unsigned   expected     = 0;
    const auto [end, error] = std::from_chars(suffix.data(), suffix.data() + 2, expected, 16);
    if (error != std::errc{} || end != suffix.data() + suffix.size()) {
        return 0;
    }
    auto     payload  = sentence.substr(1, sentence.size() - 4);
    unsigned checksum = 0;
    for (unsigned char byte : payload) {
        if (byte < 32 || byte > 126 || byte == '*' || byte == '$') {
            return 0;
        }
        checksum ^= byte;
    }
    if (checksum != expected) {
        return 0;
    }

    // Keep empty fields to preserve the indexes defined by the sentence format.
    for (std::size_t index = 0; index < fields.size(); ++index) {
        const auto comma = payload.find(',');
        fields[index]    = payload.substr(0, comma);
        if (comma == std::string_view::npos) {
            return index + 1;
        }
        payload.remove_prefix(comma + 1);
    }
    return 0;
}

/**
 * @brief Identify NMEA fix modes derived from dead reckoning, input, or simulation.
 * @param mode Mode field, possibly containing one character per constellation.
 * @return True if the field includes a satellite-derived mode.
 */
bool HasSatelliteMode(std::string_view mode) noexcept {
    return mode.find_first_of("ADFRP") != std::string_view::npos;
}

}  // namespace

/**
 * @brief Parse and validate one NMEA position report.
 * @param sentence Raw checksummed sentence.
 * @param receivedAt Reception time used for reports without a calendar date.
 * @return Decoded position or the reason no fix could be decoded.
 */
PositionResult ParseNmeaPosition(
    std::string_view                      sentence,
    std::chrono::system_clock::time_point receivedAt) noexcept {
    std::array<std::string_view, 32> fields{};
    const auto                       count = SplitSentence(sentence, fields);
    if (count == 0 || fields[0].size() != 5) {
        return PositionResult::Failure(Error::INVALID_DATA);
    }

    // All supported talker IDs share the same three-character message identifiers.
    const auto type = fields[0].substr(2);
    const bool rmc  = type == "RMC";
    const bool gga  = type == "GGA";
    const bool gns  = type == "GNS";
    const bool gll  = type == "GLL";
    if (!rmc && !gga && !gns && !gll) {
        return PositionResult::Failure(Error::UNSUPPORTED);
    }
    if (count < (rmc ? 10u : gll ? 7u : 10u)) {
        return PositionResult::Failure(Error::INVALID_DATA);
    }

    Position position;
    position.source_ = PositionSource::SATELLITE;
    if (rmc || gll) {
        const auto status = fields[rmc ? 2 : 6];
        const auto mode   = fields[rmc ? 12 : 7];
        if (status != "A" || mode == "N") {
            return PositionResult::Failure(Error::PROVIDER_UNAVAILABLE);
        }
        if (!mode.empty() && !HasSatelliteMode(mode)) {
            position.source_ = PositionSource::UNKNOWN;
        }
    } else if (gga) {
        const auto quality = ReadNumber<unsigned>(fields[6]);
        if (!quality) {
            return PositionResult::Failure(Error::INVALID_DATA);
        }
        if (*quality == 0) {
            return PositionResult::Failure(Error::PROVIDER_UNAVAILABLE);
        }
        if (*quality > 5) {
            position.source_ = PositionSource::UNKNOWN;
        }
    } else {
        if (fields[6].empty() || fields[6].find_first_not_of('N') == std::string_view::npos) {
            return PositionResult::Failure(Error::PROVIDER_UNAVAILABLE);
        }
        if (!HasSatelliteMode(fields[6])) {
            position.source_ = PositionSource::UNKNOWN;
        }
    }

    const auto first     = rmc ? 3 : gll ? 1 : 2;
    const auto latitude  = ReadCoordinate(fields[first], fields[first + 1], true);
    const auto longitude = ReadCoordinate(fields[first + 2], fields[first + 3], false);
    const auto timestamp =
        ReadTimestamp(fields[gll ? 5 : 1], rmc ? fields[9] : std::string_view{}, receivedAt);
    if (!latitude || !longitude || !timestamp || (rmc && fields[9].empty())) {
        return PositionResult::Failure(Error::INVALID_DATA);
    }
    position.latitude_  = *latitude;
    position.longitude_ = *longitude;
    position.timestamp_ = *timestamp;

    if (gns || (gga && fields[10] == "M")) {
        position.altitude_meters_ = ReadDecimal(fields[9]);
    }
    if (rmc) {
        if (const auto knots = ReadDecimal(fields[7]); knots && *knots >= 0) {
            position.speed_meters_per_second_ = *knots * (1852.0 / 3600.0);
        }
        if (const auto course = ReadDecimal(fields[8]); course && *course >= 0 && *course <= 360) {
            position.course_degrees_ = *course == 360 ? 0 : *course;
        }
    }
    return PositionResult::Success(position);
}

}  // namespace XOS::Location
