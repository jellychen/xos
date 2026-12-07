/**
 * @file ignore.cc
 * @brief Builds portable shell-pattern filters for directory copies.
 */

#include "shutil.h"
#include "../../path/detail.h"

#include <algorithm>

namespace XOS::Common::Shutil {
namespace {

/**
 * @brief Match a shell bracket expression at the start of a pattern.
 * @param pattern Pattern beginning with a left bracket.
 * @param unit Current name byte.
 * @return Number of pattern bytes consumed on a match, or zero.
 */
std::size_t MatchBracket(std::string_view pattern, char unit) {
    const bool negate = pattern.starts_with("[!");
    const auto first  = negate ? std::size_t{2} : std::size_t{1};
    const auto close =
        pattern.find(']', first + (first < pattern.size() && pattern[first] == ']' ? 1 : 0));
    if (close == pattern.npos) {
        return unit == '[' ? 1 : 0;
    }
    bool       matched = false;
    const auto value   = static_cast<unsigned char>(unit);
    for (auto index = first; index < close; ++index) {
        const auto start = static_cast<unsigned char>(pattern[index]);
        if (index + 2 < close && pattern[index + 1] == '-') {
            const auto end = static_cast<unsigned char>(pattern[index + 2]);
            matched        = matched || (start <= value && value <= end);
            index += 2;
        } else {
            matched = matched || start == value;
        }
    }
    return matched != negate ? close + 1 : 0;
}

/**
 * @brief Return the size of the leading UTF-8 character, falling back to one raw byte.
 * @param text Nonempty remaining filename.
 * @return Bytes to skip for a single wildcard character.
 */
std::size_t CharacterSize(std::string_view text) {
    std::size_t next = 1;
    while (next < text.size() && next < 4 &&
           (static_cast<unsigned char>(text[next]) & 0xc0U) == 0x80U) {
        ++next;
    }
    return next;
}

/**
 * @brief Match shell wildcard patterns with one retry point for the most recent star.
 * @param name Filename in the host comparison spelling.
 * @param pattern Wildcard expression with question mark, star and bracket classes.
 * @return True if the pattern covers the complete name.
 */
bool Match(std::string_view name, std::string_view pattern) {
    auto        star   = pattern.npos;
    std::size_t retry  = 0;
    std::size_t index  = 0;
    std::size_t cursor = 0;
    while (index < name.size()) {
        if (cursor < pattern.size() && pattern[cursor] == '*') {
            star  = ++cursor;
            retry = index;
            continue;
        }
        if (cursor < pattern.size()) {
            const auto unit = pattern[cursor];
            if (unit == '?') {
                index += CharacterSize(name.substr(index));
                ++cursor;
                continue;
            }
            const auto count = unit == '[' ? MatchBracket(pattern.substr(cursor), name[index])
                                           : static_cast<std::size_t>(unit == name[index]);
            if (count) {
                cursor += count;
                ++index;
                continue;
            }
        }
        if (star == pattern.npos) {
            return false;
        }
        retry += CharacterSize(name.substr(retry));
        index  = retry;
        cursor = star;
    }
    return pattern.substr(cursor).find_first_not_of('*') == pattern.npos;
}

}  // namespace

/**
 * @brief Own a normalized pattern set and return matched names from a borrowed directory list.
 * @param patterns Input pattern views.
 * @return Callable that accepts a directory and its immediate entries.
 */
IgnoreCallback IgnorePatterns(std::span<const std::string_view> patterns) {
    std::vector<std::string> owned;
    owned.reserve(patterns.size());
    for (const auto pattern : patterns) {
        owned.push_back(Path::NormCase(pattern));
    }
    return [patterns = std::move(owned)](
               const std::filesystem::path&, std::span<const std::filesystem::path> names) {
        std::vector<std::filesystem::path> result;
        for (const auto& name : names) {
            const auto spelling = Path::NormCase(name);
            if (std::any_of(patterns.begin(), patterns.end(), [&spelling](const auto& pattern) {
                    return Match(spelling, pattern);
                })) {
                result.push_back(name);
            }
        }
        return result;
    };
}

}  // namespace XOS::Common::Shutil
