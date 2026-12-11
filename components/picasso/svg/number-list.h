/**
 * @file number-list.h
 * @brief Locale-independent scanning of SVG numbers and path commands.
 */

#ifndef XOS_PICASSO_SVG_NUMBER_LIST_H
#define XOS_PICASSO_SVG_NUMBER_LIST_H

#include "../geometry/point.h"

#include <string_view>

namespace XOS::Picasso::Detail {

/**
 * @brief Tests the whitespace characters admitted in SVG and XML.
 * @param character Byte from a markup or attribute string.
 * @return Whether the byte is ASCII whitespace in XML.
 */
[[nodiscard]] constexpr bool IsSvgSpace(char character) noexcept {
    return character == ' ' || character == '\t' || character == '\r' || character == '\n';
}

/**
 * @brief Removes leading and trailing SVG whitespace.
 * @param text Attribute text.
 * @return The borrowed portion containing its value.
 */
[[nodiscard]] std::string_view TrimSvg(std::string_view text) noexcept;

/**
 * @brief Reports a malformed or unsupported SVG construct through the configured error policy.
 * @param message Description of the failing SVG construct.
 */
[[noreturn]] void InvalidSvg(const char* message);

/**
 * @brief Scans a borrowed SVG numeric value without allocation.
 */
class NumberList {
public:

    /**
     * @brief Starts scanning an attribute value.
     * @param text Source text, retained by the caller during scanning.
     */
    explicit NumberList(std::string_view text) noexcept;

    /**
     * @brief Checks whether the attribute has any bytes left besides whitespace.
     * @return True once the attribute is exhausted.
     */
    [[nodiscard]] bool Empty() noexcept;

    /**
     * @brief Checks for the start of a number or its separating comma.
     * @return Whether the following token belongs to the current command.
     */
    [[nodiscard]] bool HasNumber() noexcept;

    /**
     * @brief Consumes a finite SVG number after optional whitespace and comma.
     * @return The parsed double.
     */
    [[nodiscard]] double Read();

    /**
     * @brief Consumes a pair of numbers.
     * @return Coordinate pair in attribute units.
     */
    [[nodiscard]] Point ReadPoint();

    /**
     * @brief Consumes a single SVG arc flag, including adjacent flags.
     * @return Whether the flag contains the byte 1.
     */
    [[nodiscard]] bool ReadFlag();

    /**
     * @brief Consumes a single ASCII path command.
     * @return The command byte with its original case.
     */
    [[nodiscard]] char ReadCommand();

    /**
     * @brief Requires the cursor to be exhausted after a parameter list.
     */
    void RequireEnd();

private:

    /**
     * @brief Consumes leading whitespace and at most one comma.
     */
    void SkipSeparator();

    /**
     * @brief Unconsumed attribute bytes.
     */
    std::string_view text_;

    /**
     * @brief Whether a numeric operand already permits a following comma.
     */
    bool separator_allowed_ = false;
};

}

#endif
