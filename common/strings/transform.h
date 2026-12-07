/**
 * @file transform.h
 * @brief Builds new byte strings from borrowed input.
 */

#ifndef COMMON_STRINGS_TRANSFORM_H
#define COMMON_STRINGS_TRANSFORM_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace XOS::Common {

/**
 * @brief Controls placement of a string when padding is required.
 */
enum class StringAlignment {
    /**
     * @brief Place padding after the input.
     */
    LEFT,

    /**
     * @brief Distribute padding on both sides.
     */
    CENTER,

    /**
     * @brief Place padding before the input.
     */
    RIGHT,
};

/**
 * @brief Map each byte value to its replacement during translation.
 */
using ByteTranslationTable = std::array<std::uint8_t, 256>;

/**
 * @brief Join byte views using a separator and reserve the complete result once.
 * @param parts Borrowed pieces, in output order.
 * @param separator Bytes placed between pieces.
 * @return Owned concatenation.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
[[nodiscard]] std::string Join(
    std::span<const std::string_view> parts,
    std::string_view                  separator = {});

/**
 * @brief Join owned strings by reference without constructing a separate view array.
 * @param parts Borrowed strings, in output order.
 * @param separator Bytes placed between pieces.
 * @return Owned concatenation.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
[[nodiscard]] std::string Join(std::span<const std::string> parts, std::string_view separator = {});

/**
 * @brief Replace up to the requested number of nonoverlapping matches from the left.
 * @param text Borrowed source bytes.
 * @param needle Sequence to replace. An empty needle matches between bytes and at both ends.
 * @param replacement Bytes to insert at each match.
 * @param maxReplacements Maximum number of matches to replace.
 * @return Owned result.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
[[nodiscard]] std::string Replace(
    std::string_view text,
    std::string_view needle,
    std::string_view replacement,
    std::size_t      maxReplacements = std::string_view::npos);

/**
 * @brief Pad a string to a minimum byte width.
 * @param text Borrowed source bytes.
 * @param width Minimum result width in bytes.
 * @param alignment Placement of the input within the padded result.
 * @param fill Byte repeated in the padding.
 * @return Owned padded string or a copy of the source when it already fits.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
[[nodiscard]] std::string Pad(
    std::string_view text,
    std::size_t      width,
    StringAlignment  alignment = StringAlignment::LEFT,
    char             fill      = ' ');

/**
 * @brief Pad to a minimum byte width with zeros after any leading numeric sign.
 * @param text Borrowed source bytes.
 * @param width Minimum result width in bytes.
 * @return Owned padded result.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
[[nodiscard]] std::string ZeroFill(std::string_view text, std::size_t width);

/**
 * @brief Expand tabs to the next tab stop and restart the column at CR or LF.
 * @param text Borrowed source bytes.
 * @param tabSize Tab stop interval in bytes, or zero to remove tabs.
 * @return Owned string with tabs replaced by spaces.
 * @throws std::length_error If the result exceeds string capacity.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
[[nodiscard]] std::string ExpandTabs(std::string_view text, std::size_t tabSize = 8);

/**
 * @brief Build a byte translation table with identity mappings for unspecified bytes.
 * @param from Source bytes to map.
 * @param to Replacement byte for each corresponding source byte.
 * @return Table of 256 mappings. Repeated source bytes use their last mapping.
 * @throws std::invalid_argument If from and to have different lengths.
 */
[[nodiscard]] ByteTranslationTable MakeTranslationTable(std::string_view from, std::string_view to);

/**
 * @brief Remove selected bytes and translate the rest with a reusable table.
 * @param text Borrowed source bytes.
 * @param table Mapping borrowed without copying.
 * @param remove Input bytes to omit before translation.
 * @return Owned transformed result.
 * @throws std::bad_alloc If result storage cannot be allocated.
 */
[[nodiscard]] std::string
Translate(std::string_view text, const ByteTranslationTable& table, std::string_view remove = {});

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_TRANSFORM_H
