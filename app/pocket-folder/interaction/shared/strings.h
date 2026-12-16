/**
 * @file strings.h
 * @brief Resolves the desktop catalog and formats localized storage feedback.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_SHARED_STRINGS_H
#define APP_POCKET_FOLDER_INTERACTION_SHARED_STRINGS_H

#include "../../biz/storage/disk.h"

namespace XOS::PocketFolder {

/**
 * @brief Select a supported locale with English fallback.
 * @param locale Language tag.
 * @return True on successful installation.
 */
[[nodiscard]] bool SetLanguage(const std::string& locale);

/**
 * @brief Read the active UI language.
 * @return Two-letter language tag.
 */
[[nodiscard]] std::string Language();

/**
 * @brief Resolve a user-facing message.
 * @param id Stable resource identifier.
 * @return Localized UTF-8 text.
 */
[[nodiscard]] std::string Text(std::string_view id);

/**
 * @brief Explain the action required after a storage operation.
 * @param status Engine status.
 * @return Localized user feedback.
 */
[[nodiscard]] std::string Explain(Status status);

/**
 * @brief Show a snapshot timestamp in local time.
 * @param micros Unix time in microseconds.
 * @return Local date and 24-hour time.
 */
[[nodiscard]] std::string Date(std::int64_t micros);

/**
 * @brief Present a byte counter with bounded precision.
 * @param bytes Nonnegative byte count.
 * @return Formatted binary size.
 */
[[nodiscard]] std::string Size(std::uint64_t bytes);

/**
 * @brief Render a compact date for an entry in the overview.
 * @param micros Unix timestamp in microseconds.
 * @return Local time for today or the date of an older revision.
 */
[[nodiscard]] std::string ShortDate(std::int64_t micros);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_SHARED_STRINGS_H
