/**
 * @file civil-date.h
 * @brief Provides Gregorian date-only helpers shared by the calendar and date picker.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_CIVIL_DATE_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_CIVIL_DATE_H

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

namespace XOS::UI::Detail {

/**
 * @brief Earliest selectable civil date.
 */
inline constexpr auto kFirstCivilDate = std::chrono::year(1) / 1 / 1;

/**
 * @brief Latest selectable civil date.
 */
inline constexpr auto kLastCivilDate = std::chrono::year(9999) / 12 / 31;

/**
 * @brief Check whether a date can be selected and serialized as four-digit ISO 8601.
 * @param date Gregorian date with no time zone.
 * @return True for valid dates in years 1 through 9999.
 */
[[nodiscard]] bool IsCivilDate(std::chrono::year_month_day date) noexcept;

/**
 * @brief Parse a strict date-only value.
 * @param text ASCII date in YYYY-MM-DD form.
 * @return Valid civil date, or empty when malformed or nonexistent.
 */
[[nodiscard]] std::optional<std::chrono::year_month_day> ParseCivilDate(std::string_view text);

/**
 * @brief Serialize a valid civil date for events and declarative properties.
 * @param date Valid date in the supported range.
 * @return Date in YYYY-MM-DD form.
 */
[[nodiscard]] std::string FormatCivilDate(std::chrono::year_month_day date);

/**
 * @brief Resolve the date shown in the current local time zone.
 * @return Current local date clamped to the supported civil range.
 */
[[nodiscard]] std::chrono::year_month_day LocalCivilDate() noexcept;

}

#endif
