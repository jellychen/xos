/**
 * @file wavefront-text.h
 * @brief Reads the text record and path conventions shared by OBJ and MTL.
 */

#ifndef NXR_RENDER_ASSET_OBJ_WAVEFRONT_TEXT_H
#define NXR_RENDER_ASSET_OBJ_WAVEFRONT_TEXT_H

#include <algorithm>
#include <filesystem>
#include <istream>
#include <string>
#include <string_view>

namespace XOS::Nerion::Detail {

/**
 * @brief Trim ASCII spacing used to separate Wavefront records and field names.
 * @param value Borrowed text to trim.
 * @return View into the original string without surrounding whitespace.
 */
[[nodiscard]] inline std::string_view TrimWavefront(std::string_view value) noexcept {
    constexpr std::string_view white = " \t\r\n";
    const auto                 first = value.find_first_not_of(white);
    return first == std::string_view::npos
               ? std::string_view{}
               : value.substr(first, value.find_last_not_of(white) - first + 1);
}

/**
 * @brief Read a continued OBJ or MTL statement, preserving comments inside quoted filenames.
 * @param input Source text stream.
 * @param record Output storage for the logical record.
 * @param lineNumber Physical line count used for diagnostics.
 * @return Whether a record was read.
 */
inline bool ReadWavefrontLine(std::istream& input, std::string& record, std::size_t& lineNumber) {
    if (!std::getline(input, record)) {
        return false;
    }
    ++lineNumber;
    for (std::string next; !record.empty();) {
        bool quoted = false;
        for (std::size_t i = 0; i < record.size(); ++i) {
            if (record[i] == '"') {
                quoted = !quoted;
            } else if (record[i] == '#' && !quoted) {
                record.resize(i);
                break;
            }
        }
        // Only the statement itself can be continued. A backslash in a comment does not
        // consume the following statement.
        const auto end = record.find_last_not_of(" \t\r");
        if (end == std::string::npos || record[end] != '\\' || !std::getline(input, next)) {
            break;
        }
        ++lineNumber;
        record.resize(end);
        record += ' ';
        record += next;
    }
    return true;
}

/**
 * @brief Read the remaining text after the keyword or after the texture options.
 * @param statement Stream positioned before the text field.
 * @return File or object name with embedded spaces preserved.
 */
[[nodiscard]] inline std::string WavefrontRemainder(std::istream& statement) {
    std::string value;
    std::getline(statement >> std::ws, value);
    return std::string{TrimWavefront(value)};
}

/**
 * @brief Convert a quoted or unquoted Wavefront filename to a portable filesystem path.
 * @param value Filename as authored in the OBJ or MTL.
 * @return UTF-8 path with forward separators on every platform.
 */
[[nodiscard]] inline std::filesystem::path WavefrontPath(std::string_view value) {
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        value = value.substr(1, value.size() - 2);
    }
    std::u8string portable(value.begin(), value.end());
    std::ranges::replace(portable, u8'\\', u8'/');
    return std::filesystem::path{portable};
}

/**
 * @brief Decode a Wavefront sRGB color component into the renderer's linear space.
 * @param channel Authored color factor.
 * @return Linear material or vertex color component.
 */
[[nodiscard]] float DecodeWavefrontColor(float channel) noexcept;

}  // namespace XOS::Nerion::Detail
#endif
