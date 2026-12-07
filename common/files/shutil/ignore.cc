/**
 * @file ignore.cc
 * @brief Builds portable shell-pattern filters for directory copies.
 */

#include "shutil.h"
#include "../../path/detail.h"
#include "../../strings/utf8.h"

#include <algorithm>

namespace XOS::Common::Shutil {
namespace {

/**
 * @brief Consume one filename character, retaining malformed filesystem bytes individually.
 * @param text Nonempty cursor into a filename or pattern.
 * @return A Unicode scalar or a surrogate escape for a malformed byte.
 */
char32_t ReadFilenameUnit(std::string_view& text) noexcept {
    const auto byte = static_cast<unsigned char>(text.front());
    if (byte >= 0x80) {
        if (const auto scalar = ConsumeUtf8(text)) {
            return *scalar;
        }
    }
    text.remove_prefix(1);
    return byte < 0x80 ? byte : 0xdc00 + byte;
}

/**
 * @brief Match a shell bracket expression at the start of a pattern.
 * @param pattern Pattern beginning with a left bracket.
 * @param unit Current filename character or malformed byte.
 * @return Number of pattern bytes consumed on a match, or zero.
 */
std::size_t MatchBracket(std::string_view pattern, char32_t unit) noexcept {
    const bool negate = pattern.starts_with("[!");
    const auto first  = negate ? std::size_t{2} : std::size_t{1};
    const auto close =
        pattern.find(']', first + (first < pattern.size() && pattern[first] == ']' ? 1 : 0));
    if (close == pattern.npos) {
        return unit == '[' ? 1 : 0;
    }
    bool matched = false;
    auto items   = pattern.substr(first, close - first);
    while (!items.empty()) {
        const auto start = ReadFilenameUnit(items);
        if (items.size() > 1 && items.front() == '-') {
            items.remove_prefix(1);
            const auto end = ReadFilenameUnit(items);
            matched        = matched || (start <= unit && unit <= end);
        } else {
            matched = matched || start == unit;
        }
    }
    return matched != negate ? close + 1 : 0;
}

/**
 * @brief Match one literal, question mark or bracket expression.
 * @param pattern Nonempty remainder of the wildcard pattern.
 * @param unit Current filename character or malformed byte.
 * @return Number of matching bytes to advance in the pattern, or zero.
 */
std::size_t MatchUnit(std::string_view pattern, char32_t unit) noexcept {
    if (pattern.front() == '?') {
        return 1;
    }
    if (pattern.front() == '[') {
        return MatchBracket(pattern, unit);
    }
    const auto start = pattern.size();
    return ReadFilenameUnit(pattern) == unit ? start - pattern.size() : 0;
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
            auto       remaining = name.substr(index);
            const auto unit      = ReadFilenameUnit(remaining);
            const auto count     = MatchUnit(pattern.substr(cursor), unit);
            if (count) {
                cursor += count;
                index = name.size() - remaining.size();
                continue;
            }
        }
        if (star == pattern.npos) {
            return false;
        }
        auto remaining = name.substr(retry);
        static_cast<void>(ReadFilenameUnit(remaining));
        retry  = name.size() - remaining.size();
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
#ifdef _WIN32
            const auto spelling = Path::NormCase(name);
#else
            // POSIX comparison uses the existing native bytes without case conversion.
            const auto& spelling = name.native();
#endif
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
