/**
 * @file scan.h
 * @brief Shares row parsing and point budgets across scan encodings.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_SCAN_H
#define TS_SOLID_IO_SCAN_H

#include "codec.h"

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Limits retained samples and total decoded channels for a single cloud.
 */
constexpr std::size_t kMaxPoints  = 5'000'000;
constexpr std::size_t kMaxScalars = 16u << 20;

/**
 * @brief Borrows the next physical line and consumes a single line ending.
 * @param text Remaining source, including any binary payload after the header.
 * @return Line without surrounding whitespace.
 */
[[nodiscard]] inline std::string_view Line(std::string_view& text) noexcept {
    const auto end  = text.find('\n');
    const auto line = Trim(text.substr(0, end));
    text.remove_prefix(end == text.npos ? text.size() : end + 1);
    return line;
}

/**
 * @brief Consumes one field without allocating temporary strings.
 * @param text Remaining values.
 * @param separators Delimiter characters.
 * @return The next token, empty at end of input.
 */
[[nodiscard]] inline std::string_view Token(
    std::string_view& text,
    std::string_view  separators = " \t\r\n") noexcept {
    const auto first = text.find_first_not_of(separators);
    if (first == text.npos) {
        text = {};
        return {};
    }
    const auto end   = text.find_first_of(separators, first);
    const auto field = text.substr(first, end - first);
    text.remove_prefix(end == text.npos ? text.size() : end);
    return field;
}

/**
 * @brief Infers the encoding without trimming binary payloads.
 * @param bytes Original document.
 * @return Known scan format or AUTO.
 */
[[nodiscard]] GeometryFormat DetectScan(std::string_view bytes) noexcept;

/**
 * @brief Decodes point data in the selected format.
 * @param bytes Complete document.
 * @param result Private staging object with the chosen format.
 * @return Status for the entire scan.
 */
[[nodiscard]] ReadStatus ReadScan(std::string_view bytes, Geometry& result);

/**
 * @brief Writes a scan in the selected format.
 * @param cloud Validated point data.
 * @param format Explicit scan encoding.
 * @param output Buffer kept unchanged on failure.
 * @return True only when all columns could be represented.
 */
[[nodiscard]] bool WriteScan(const PointCloud& cloud, GeometryFormat format, std::string& output);
}

}

#endif
