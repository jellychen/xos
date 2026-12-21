/**
 * @file fnmatch.cc
 * @brief Allocation-free pattern matching in the native single-byte C locale.
 */

#include "user/include/fnmatch.h"

#include "user/include/ctype.h"
#include "user/include/string.h"

namespace {

/**
 * @brief Applies case folding without passing negative char values to ctype.
 * @param byte Input or pattern byte.
 * @param flags Matching options.
 * @return Comparable byte in the active case mode.
 */
unsigned Fold(unsigned char byte, int flags) noexcept {
    return flags & FNM_CASEFOLD ? tolower(byte) : byte;
}

/**
 * @brief Resolves one named C locale class inside a bracket expression.
 * @param name First byte following the opening colon.
 * @param size Class name length.
 * @param value Candidate byte.
 * @param flags Matching options.
 * @return One or zero for membership or -1 for an unknown class.
 */
int TestClass(const char* name, size_t size, unsigned char value, int flags) noexcept {
    static constexpr const char* names[] = {
        "alnum",
        "alpha",
        "blank",
        "cntrl",
        "digit",
        "graph",
        "lower",
        "print",
        "punct",
        "space",
        "upper",
        "xdigit"};
    static constexpr int (*tests[])(int) = {
        isalnum,
        isalpha,
        isblank,
        iscntrl,
        isdigit,
        isgraph,
        islower,
        isprint,
        ispunct,
        isspace,
        isupper,
        isxdigit};
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); ++i) {
        if (strlen(names[i]) == size && !memcmp(names[i], name, size)) {
            const auto test = tests[i];
            if ((flags & FNM_CASEFOLD) && (test == islower || test == isupper)) {
                return !!isalpha(value);
            }
            return !!test(value);
        }
    }
    return -1;
}

/**
 * @brief Reads one byte or a single-byte collating or equivalence element.
 * @param cursor Pattern cursor advanced past the element.
 * @param flags Matching options.
 * @return Unsigned byte or -1 for an incomplete element.
 */
int Element(const char*& cursor, int flags) noexcept {
    if (*cursor == '[' && (cursor[1] == '.' || cursor[1] == '=')) {
        if (!cursor[2] || cursor[3] != cursor[1] || cursor[4] != ']') {
            return -1;
        }
        cursor += 5;
        return static_cast<unsigned char>(cursor[-3]);
    }
    if (*cursor == '\\' && !(flags & FNM_NOESCAPE)) {
        ++cursor;
    }
    return *cursor ? static_cast<unsigned char>(*cursor++) : -1;
}

/**
 * @brief Evaluates a bracket list, leaving the opening bracket literal on invalid syntax.
 * @param pattern Cursor immediately after the opening bracket.
 * @param value Candidate byte.
 * @param flags Matching options.
 * @return True when the list or literal accepts the byte.
 */
bool Bracket(const char*& pattern, unsigned char value, int flags) noexcept {
    const char* cursor   = pattern;
    const bool  negative = *cursor == '!';
    cursor += negative;
    bool found = false;
    do {
        if (cursor[0] == '[' && cursor[1] == ':') {
            const char* name = cursor + 2;
            cursor           = name;
            while (isalpha(static_cast<unsigned char>(*cursor))) {
                ++cursor;
            }
            const int member = TestClass(name, cursor - name, value, flags);
            if (member < 0 || cursor[0] != ':' || cursor[1] != ']') {
                return value == '[';
            }
            found |= member != 0;
            cursor += 2;
        } else {
            const int first = Element(cursor, flags);
            if (first < 0 || ((flags & FNM_PATHNAME) && first == '/')) {
                return value == '[';
            }
            if (*cursor == '-' && cursor[1] != ']') {
                ++cursor;
                const int last = Element(cursor, flags);
                if (last < 0 || ((flags & FNM_PATHNAME) && last == '/')) {
                    return value == '[';
                }
                found |= first <= value && value <= last;
                if (flags & FNM_CASEFOLD) {
                    const int other = islower(value) ? toupper(value) : tolower(value);
                    found |= first <= other && other <= last;
                }
            } else {
                found |= Fold(first, flags) == Fold(value, flags);
            }
        }
    } while (*cursor && *cursor != ']');
    if (!*cursor) {
        return value == '[';
    }
    pattern = cursor + 1;
    return negative != found;
}

}  // namespace

/**
 * @brief Matches without recursion by extending the last star within its component.
 * @param pattern NUL-terminated pattern.
 * @param string NUL-terminated input.
 * @param flags Matching and quoting options.
 * @return Zero for a complete match, otherwise FNM_NOMATCH.
 */
extern "C" int fnmatch(const char* pattern, const char* string, int flags) noexcept {
    const char* retry    = nullptr;
    const char* consumed = nullptr;
    const bool  path     = flags & FNM_PATHNAME;
    const bool  escape   = !(flags & FNM_NOESCAPE);
    bool        leading  = true;
    while (*string) {
        const bool  separator = path && *string == '/';
        const bool  hidden    = leading && (flags & FNM_PERIOD) && *string == '.';
        const bool  quoted    = escape && *pattern == '\\';
        const char* next      = pattern + quoted;
        if (hidden && *next != '.') {
            return FNM_NOMATCH;
        }
        if (!quoted && *next == '*') {
            retry    = ++pattern;
            consumed = string;
            continue;
        }

        const char token = *next;
        if (token) {
            ++next;
        }
        bool matches = false;
        if (!quoted && token == '[') {
            matches = !separator && Bracket(next, *string, flags);
        } else if (!quoted && token == '?') {
            matches = !separator;
        } else {
            matches = Fold(token, flags) == Fold(*string, flags);
        }
        if (matches) {
            if (separator) {
                retry = nullptr;
            }
            leading = separator;
            ++string;
            pattern = next;
        } else if (retry && (!path || *consumed != '/')) {
            pattern = retry;
            string  = ++consumed;
            leading = false;
        } else {
            return FNM_NOMATCH;
        }
    }
    while (*pattern == '*') {
        ++pattern;
    }
    return *pattern ? FNM_NOMATCH : 0;
}
