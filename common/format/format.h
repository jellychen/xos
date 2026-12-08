/**
 * @file format.h
 * @brief Exposes the bundled {fmt} library through XOS::Common.
 */

#ifndef COMMON_FORMAT_FORMAT_H
#define COMMON_FORMAT_FORMAT_H

#include "fmt/format.h"

#include <string>
#include <utility>

namespace XOS::Common {

/**
 * @brief Provides access to upstream {fmt} types and functions.
 */
namespace Fmt = ::fmt;

/**
 * @brief Formats arguments into a new string with compile-time format checks for literals.
 * @param pattern Format string. Use Fmt::runtime for a runtime-selected pattern.
 * @param args Values forwarded to {fmt} without an intermediate copy.
 * @return The formatted string.
 * @throws Fmt::format_error If a runtime pattern is invalid for the arguments.
 */
template <typename... Args>
[[nodiscard]] std::string Format(Fmt::format_string<Args...> pattern, Args&&... args) {
    return Fmt::format(pattern, std::forward<Args>(args)...);
}

/**
 * @brief Formats arguments into a new string using the supplied locale.
 * @param locale Borrowed locale for locale-dependent format specifiers.
 * @param pattern Format string. Use Fmt::runtime for a runtime-selected pattern.
 * @param args Values forwarded to {fmt} without an intermediate copy.
 * @return The formatted string.
 * @throws Fmt::format_error If a runtime pattern is invalid for the arguments.
 */
template <typename... Args>
[[nodiscard]] std::string
Format(Fmt::locale_ref locale, Fmt::format_string<Args...> pattern, Args&&... args) {
    return Fmt::format(locale, pattern, std::forward<Args>(args)...);
}

/**
 * @brief Formats arguments directly to an output iterator.
 */
using ::fmt::format_to;

/**
 * @brief Writes at most the requested number of characters and reports the full output size.
 */
using ::fmt::format_to_n;

/**
 * @brief Returns the number of characters the formatted result would contain.
 */
using ::fmt::formatted_size;

/**
 * @brief Formats a runtime pattern using a borrowed argument list.
 */
using ::fmt::vformat;

}  // namespace XOS::Common

#endif  // COMMON_FORMAT_FORMAT_H
