/**
 * @file iso-parser.cc
 * @brief Parses deterministic ISO dates and ECMAScript-style date-times.
 */

#include "date.h"

#include <cstddef>

namespace XOS::Common {
namespace {

/**
 * @brief Cursor-based parser for one borrowed ISO date or date-time.
 */
class IsoParser final {
public:

    /**
     * @brief Store the input to parse without copying it.
     * @param text Complete ISO date or date-time.
     */
    explicit IsoParser(std::string_view text) noexcept : text_(text) {
    }

    /**
     * @brief Parse calendar fields, optional time and optional time zone offset.
     * @return Supported date or no value on invalid input.
     */
    [[nodiscard]] std::optional<Date> Read() noexcept {
        DateFields fields;
        if (!ReadDate(fields)) {
            return std::nullopt;
        }
        if (text_.empty()) {
            return Date::FromFields(fields);
        }
        if (!Consume('T') || !ReadTime(fields)) {
            return std::nullopt;
        }
        if (text_.empty()) {
            return Date::FromLocalFields(fields);
        }
        if (Consume('Z')) {
            return text_.empty() ? Date::FromFields(fields) : std::nullopt;
        }

        // Fixed numeric offsets follow the same sign convention as ISO 8601.
        const bool negative = Consume('-');
        if (!negative && !Consume('+')) {
            return std::nullopt;
        }
        const auto hours = ReadDigits(2);
        static_cast<void>(Consume(':'));
        const auto minutes = ReadDigits(2);
        if (!hours || !minutes || *hours > 23 || *minutes > 59 || !text_.empty()) {
            return std::nullopt;
        }
        const auto offset = *hours * 60 + *minutes;
        return Date::FromFields(fields, std::chrono::minutes(negative ? -offset : offset));
    }

private:

    /**
     * @brief Advance past an expected delimiter.
     * @param value Expected byte.
     * @return True when the requested delimiter was present.
     */
    [[nodiscard]] bool Consume(char value) noexcept {
        if (text_.empty() || text_.front() != value) {
            return false;
        }
        text_.remove_prefix(1);
        return true;
    }

    /**
     * @brief Parse a fixed number of decimal digits.
     * @param count Number of digits, at most six.
     * @return Parsed nonnegative value or no value when digits are missing.
     */
    [[nodiscard]] std::optional<std::int32_t> ReadDigits(std::size_t count) noexcept {
        if (text_.size() < count) {
            return std::nullopt;
        }
        std::int32_t value = 0;
        for (const char digit : text_.substr(0, count)) {
            if (digit < '0' || digit > '9') {
                return std::nullopt;
            }
            value = value * 10 + digit - '0';
        }
        text_.remove_prefix(count);
        return value;
    }

    /**
     * @brief Read the year and any explicit month and day.
     * @param fields Destination calendar with defaults for omitted fields.
     * @return True if the civil date exists.
     */
    [[nodiscard]] bool ReadDate(DateFields& fields) noexcept {
        const bool negative = Consume('-');
        const bool expanded = negative || Consume('+');
        const auto year     = ReadDigits(expanded ? 6 : 4);
        if (!year || (negative && *year == 0)) {
            return false;
        }
        fields.year_ = negative ? -*year : *year;

        // Month and day can be omitted in order, using January and day one by default.
        if (Consume('-')) {
            const auto month = ReadDigits(2);
            if (!month || *month < 1 || *month > 12) {
                return false;
            }
            fields.month_ = *month;
            if (Consume('-')) {
                const auto day = ReadDigits(2);
                if (!day || *day < 1 || *day > Date::DaysInMonth(fields.year_, fields.month_)) {
                    return false;
                }
                fields.day_ = *day;
            }
        }
        return true;
    }

    /**
     * @brief Read clock fields and accept 24:00 only at an exact day boundary.
     * @param fields Destination clock fields.
     * @return True if a matching clock expression was read.
     */
    [[nodiscard]] bool ReadTime(DateFields& fields) noexcept {
        const auto hour = ReadDigits(2);
        if (!hour || *hour > 24 || !Consume(':')) {
            return false;
        }
        const auto minute = ReadDigits(2);
        if (!minute || *minute > 59) {
            return false;
        }
        fields.hour_   = *hour;
        fields.minute_ = *minute;
        if (Consume(':')) {
            const auto second = ReadDigits(2);
            if (!second || *second > 59) {
                return false;
            }
            fields.second_ = *second;
            if (Consume('.') && !ReadFraction(fields)) {
                return false;
            }
        }
        return fields.hour_ != 24 ||
               (fields.minute_ == 0 && fields.second_ == 0 && fields.millisecond_ == 0);
    }

    /**
     * @brief Extend one to three fractional digits to whole milliseconds.
     * @param fields Destination fractional seconds field.
     * @return True when a supported fraction was read.
     */
    [[nodiscard]] bool ReadFraction(DateFields& fields) noexcept {
        // Read fractional digits until the zone suffix or the three-digit precision limit.
        std::size_t  digits = 0;
        std::int32_t value  = 0;
        while (digits < 3) {
            const auto digit = ReadDigits(1);
            if (!digit) {
                break;
            }
            value = value * 10 + *digit;
            ++digits;
        }
        if (digits == 0) {
            return false;
        }
        while (digits < 3) {
            value *= 10;
            ++digits;
        }
        fields.millisecond_ = value;
        return true;
    }

    /**
     * @brief Borrowed suffix not yet consumed by the parser.
     */
    std::string_view text_;
};

}  // namespace

/**
 * @brief Parse one complete ISO date or timestamp without allocating text.
 * @param text Borrowed ISO date or time.
 * @return Parsed date or no value for invalid syntax or range.
 */
std::optional<Date> Date::ParseIso8601(std::string_view text) noexcept {
    return IsoParser(text).Read();
}

}  // namespace XOS::Common
