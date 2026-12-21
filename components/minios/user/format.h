/**
 * @file format.h
 * @brief Parsed field shared by integer, text and floating conversions.
 */

#ifndef MINIOS_USER_FORMAT_H
#define MINIOS_USER_FORMAT_H

#include "user/format-output.h"

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief One conversion after parsing, before or after resolving dynamic widths.
 */
struct FormatField {
    /**
     * @brief Minimum output bytes, zero if the width is omitted.
     */
    int width_{};

    /**
     * @brief Requested precision, negative when absent.
     */
    int precision_{-1};

    /**
     * @brief One-based value argument number, zero for sequential input.
     */
    int index_{};

    /**
     * @brief Width argument number, zero for the next argument or -1 for a literal.
     */
    int width_index_{-1};

    /**
     * @brief Precision argument number, with the same encoding as the width.
     */
    int precision_index_{-1};

    /**
     * @brief Conversion code after any length modifier.
     */
    char code_{};

    /**
     * @brief Length modifier, with H and Q representing hh and ll.
     */
    char length_{};

    /**
     * @brief Plus or blank prefix for nonnegative signed conversions.
     */
    char sign_{};

    /**
     * @brief Selects left justification.
     */
    bool left_{};

    /**
     * @brief Requests zero fill after any sign and base prefix.
     */
    bool zero_{};

    /**
     * @brief Requests the alternate representation.
     */
    bool alternate_{};
};

/**
 * @brief Decodes the utility's operand-based format, rejecting va_list-only conversions.
 * @param cursor Points past the opening percent and advances to the next literal.
 * @param field Receives the flags and selected operand.
 * @return Zero or an error number.
 */
[[nodiscard]] int ParseUtilityField(const char*& cursor, FormatField& field) noexcept;

/**
 * @brief Renders a validated command-line integer with its original field flags.
 */
[[nodiscard]] bool
WriteUtilityInteger(FormatOutput& out, const FormatField& field, uint64_t value) noexcept;

/**
 * @brief Formats the exact bit representation of one binary64 argument.
 */
[[nodiscard]] bool FormatFloat(FormatOutput& out, const FormatField& field, uint64_t bits) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
