/**
 * @file source-location.h
 * @brief Captures diagnostic call sites on toolchains with partial C++20 library support.
 */

#ifndef COMMON_DIAGNOSTICS_SOURCE_LOCATION_H
#define COMMON_DIAGNOSTICS_SOURCE_LOCATION_H

#include <cstdint>

#if __has_include(<source_location>)
#include <source_location>
#endif

namespace XOS::Common {

#if defined(__cpp_lib_source_location)

/**
 * @brief Preserves the standard source-location type for existing diagnostic handlers.
 */
using SourceLocation = std::source_location;

#else

/**
 * @brief Captures caller metadata on Clang-based SDKs that omit the standard header.
 */
struct SourceLocation {
    /**
     * @brief Reads compiler-provided metadata at the caller's source expression.
     * @param file Source filename supplied by the compiler.
     * @param function Enclosing function supplied by the compiler.
     * @param line One-based source line number.
     * @param column One-based position within the source line.
     * @return Value containing the call site's source metadata.
     */
    static consteval SourceLocation current(
        const char*         file     = __builtin_FILE(),
        const char*         function = __builtin_FUNCTION(),
        std::uint_least32_t line     = __builtin_LINE(),
        std::uint_least32_t column   = __builtin_COLUMN()) noexcept {
        return {file, function, line, column};
    }

    /**
     * @brief Retrieves the compiler-owned source filename.
     * @return Filename or an empty string for a default value.
     */
    constexpr const char* file_name() const noexcept {
        return file_;
    }

    /**
     * @brief Retrieves the compiler-owned function name.
     * @return Function name or an empty string when unavailable.
     */
    constexpr const char* function_name() const noexcept {
        return function_;
    }

    /**
     * @brief Retrieves the line recorded at the call site.
     * @return One-based line or zero when unavailable.
     */
    constexpr std::uint_least32_t line() const noexcept {
        return line_;
    }

    /**
     * @brief Retrieves the column recorded at the call site.
     * @return One-based column or zero when unavailable.
     */
    constexpr std::uint_least32_t column() const noexcept {
        return column_;
    }

    // Names are compiler-owned strings. A zero coordinate indicates a default location.
    const char*         file_     = "";
    const char*         function_ = "";
    std::uint_least32_t line_     = 0;
    std::uint_least32_t column_   = 0;
};

#endif

}  // namespace XOS::Common

#endif  // COMMON_DIAGNOSTICS_SOURCE_LOCATION_H
