/**
 * @file civil-date.cc
 * @brief Implements strict date tokens and local calendar lookup.
 */

#include "civil-date.h"

#include "common/format/format.h"
#include "common/time/date.h"

#include <charconv>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kIsoDateFormat[] = "{:04}-{:02}-{:02}";

}

/**
 * @brief Reject nonexistent dates and values outside the four-digit range.
 * @param date Gregorian year, month and day.
 * @return True when the date is selectable.
 */
bool IsCivilDate(std::chrono::year_month_day date) noexcept {
    return date.ok() && date >= kFirstCivilDate && date <= kLastCivilDate;
}

/**
 * @brief Parse all digits and separators before validating the Gregorian day.
 * @param text Exact date-only token.
 * @return Parsed civil date or an empty optional.
 */
std::optional<std::chrono::year_month_day> ParseCivilDate(std::string_view text) {
    if (text.size() != 10 || text[4] != '-' || text[7] != '-') {
        return {};
    }
    const auto read = [](std::string_view field, unsigned& value) {
        const auto* end    = field.data() + field.size();
        const auto  result = std::from_chars(field.data(), end, value);
        return result.ec == std::errc{} && result.ptr == end;
    };
    unsigned year  = 0;
    unsigned month = 0;
    unsigned day   = 0;
    if (!read(text.substr(0, 4), year) || !read(text.substr(5, 2), month) ||
        !read(text.substr(8, 2), day)) {
        return {};
    }
    const auto date = std::chrono::year(static_cast<int>(year)) / month / day;
    return IsCivilDate(date) ? std::optional(date) : std::nullopt;
}

/**
 * @brief Emit a zero-padded date without applying the display locale.
 * @param date Valid date in the supported range.
 * @return Canonical date-only string.
 */
std::string FormatCivilDate(std::chrono::year_month_day date) {
    return Common::Format(
        kIsoDateFormat, int(date.year()), unsigned(date.month()), unsigned(date.day()));
}

/**
 * @brief Use the common time layer to choose today's local date.
 * @return Local Gregorian date with a UTC fallback if zone conversion fails.
 */
std::chrono::year_month_day LocalCivilDate() noexcept {
    const auto now    = XOS::Common::Date::Now();
    const auto fields = now.GetLocalFields().value_or(now.GetUtcFields());
    if (fields.year_ < 1 || fields.year_ > 9999) {
        return fields.year_ < 1 ? kFirstCivilDate : kLastCivilDate;
    }
    return std::chrono::year(fields.year_) / fields.month_ / fields.day_;
}

}
