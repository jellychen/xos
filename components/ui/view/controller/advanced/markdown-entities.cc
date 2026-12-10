/**
 * @file markdown-entities.cc
 * @brief Decodes Markdown escapes and standardized HTML character references.
 */

#include "markdown-inline.h"

#include "common/strings/utf8.h"

#include <algorithm>
#include <array>
#include <charconv>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kReplacementCharacter[] = "\uFFFD";
constexpr char kEscapeScanCharacters[] = "\\&\0";

/**
 * @brief Sorted name-to-UTF-8 mappings from the HTML named character reference table.
 */
constexpr std::pair<std::string_view, std::string_view> kEntities[]{
#include "markdown-entities.inc"
};

/**
 * @brief Recognize punctuation that can be preceded by a Markdown backslash escape.
 * @param byte Candidate ASCII byte.
 * @return True when it is in one of the defined ASCII punctuation ranges.
 */
bool IsEscapable(char byte) noexcept {
    return (byte >= '!' && byte <= '/') || (byte >= ':' && byte <= '@') ||
           (byte >= '[' && byte <= '\x60') || (byte >= '{' && byte <= '~');
}

/**
 * @brief Decode a complete semicolon-delimited character reference.
 * @param name Name or numeric reference between the ampersand and semicolon.
 * @param result Output to append to on success.
 * @return True when the source is a recognized character reference.
 */
bool AppendReference(std::string_view name, std::string& result) {
    if (!name.starts_with('#')) {
        const auto found = std::ranges::lower_bound(
            kEntities, name, {}, [](const auto& entry) { return entry.first; });
        if (found == std::end(kEntities) || found->first != name) {
            return false;
        }
        result.append(found->second);
        return true;
    }

    name.remove_prefix(1);
    const bool hex = name.starts_with('x') || name.starts_with('X');
    if (hex) {
        name.remove_prefix(1);
    }
    if (name.empty() || name.size() > (hex ? 6u : 7u)) {
        return false;
    }
    std::uint32_t scalar = 0;
    const auto    parsed =
        std::from_chars(name.data(), name.data() + name.size(), scalar, hex ? 16 : 10);
    if (parsed.ec != std::errc{} || parsed.ptr != name.data() + name.size()) {
        return false;
    }
    if (scalar == 0 || !Common::AppendUtf8(result, static_cast<char32_t>(scalar))) {
        result.append(kReplacementCharacter);
    }
    return true;
}

}

/**
 * @brief Decode escape sequences without reinterpreting the resulting text as Markdown syntax.
 * @param value Source escaped text, link destination or image path.
 * @return Decoded text.
 */
std::string DecodeMarkdownText(std::string_view value) {
    std::string result;
    result.reserve(value.size());
    constexpr std::string_view kSpecial{kEscapeScanCharacters, 3};
    while (!value.empty()) {
        const auto next = value.find_first_of(kSpecial);
        result.append(value.substr(0, next));
        if (next == std::string_view::npos) {
            break;
        }
        value.remove_prefix(next);
        const char token = value.front();
        value.remove_prefix(1);
        if (token == '\\' && !value.empty() && IsEscapable(value.front())) {
            result.push_back(value.front());
            value.remove_prefix(1);
        } else if (token == '\0') {
            result.append(kReplacementCharacter);
        } else if (token == '&') {
            const auto end = value.substr(0, 33).find(';');
            if (end != std::string_view::npos && AppendReference(value.substr(0, end), result)) {
                value.remove_prefix(end + 1);
            } else {
                result.push_back(token);
            }
        } else {
            result.push_back(token);
        }
    }
    return result;
}

}
