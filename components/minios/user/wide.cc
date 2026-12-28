/**
 * @file wide.cc
 * @brief Bounded wide memory, strings, collation and numeric input.
 */

#include "user/include/wchar.h"

#include "user/include/errno.h"
#include "user/include/limits.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/wctype.h"
#include "user/integer-parse.h"

/**
 * @brief Copies non-overlapping arrays.
 * @param output Destination array.
 * @param source Source array.
 * @param count Number of wide characters.
 * @return The destination.
 */
extern "C" wchar_t* wmemcpy(wchar_t* output, const wchar_t* source, size_t count) noexcept {
    if (count) {
        memcpy(output, source, count * sizeof(wchar_t));
    }
    return output;
}

/**
 * @brief Moves possibly overlapping arrays.
 * @param output Destination array.
 * @param source Source array.
 * @param count Number of wide characters.
 * @return The destination.
 */
extern "C" wchar_t* wmemmove(wchar_t* output, const wchar_t* source, size_t count) noexcept {
    if (count) {
        memmove(output, source, count * sizeof(wchar_t));
    }
    return output;
}

/**
 * @brief Fills a wide array.
 * @param output Destination array.
 * @param value Character value.
 * @param count Number of wide characters.
 * @return The destination.
 */
extern "C" wchar_t* wmemset(wchar_t* output, wchar_t value, size_t count) noexcept {
    for (size_t i = 0; i < count; ++i) {
        output[i] = value;
    }
    return output;
}

/**
 * @brief Searches an array including embedded nulls.
 * @param source Source array.
 * @param value Character value.
 * @param count Number of wide characters.
 * @return First occurrence or null.
 */
extern "C" wchar_t* wmemchr(const wchar_t* source, wchar_t value, size_t count) noexcept {
    for (size_t i = 0; i < count; ++i) {
        if (source[i] == value) {
            return const_cast<wchar_t*>(source + i);
        }
    }
    return nullptr;
}

/**
 * @brief Counts characters before the terminator.
 * @param text Input wide string.
 * @return String length in wide characters.
 */
extern "C" size_t wcslen(const wchar_t* text) noexcept {
    return wcsnlen(text, SIZE_MAX);
}

/**
 * @brief Measures a bounded string.
 * @param text Input wide string.
 * @param limit Maximum number of wide characters to examine.
 * @return Length excluding the terminator, capped at limit.
 */
extern "C" size_t wcsnlen(const wchar_t* text, size_t limit) noexcept {
    size_t size = 0;
    while (size < limit && text[size]) {
        ++size;
    }
    return size;
}

/**
 * @brief Compares wide strings.
 * @param left First input.
 * @param right Second input.
 * @return Negative, zero or positive according to the first difference.
 */
extern "C" int wcscmp(const wchar_t* left, const wchar_t* right) noexcept {
    return wcsncmp(left, right, SIZE_MAX);
}

/**
 * @brief Compares wide strings.
 * @param left First input.
 * @param right Second input.
 * @param limit Maximum number of wide characters to examine.
 * @return Negative, zero or positive according to the first difference.
 */
extern "C" int wcsncmp(const wchar_t* left, const wchar_t* right, size_t limit) noexcept {
    for (size_t i = 0; i < limit; ++i) {
        const auto first  = left[i];
        const auto second = right[i];
        if (first != second) {
            return first < second ? -1 : 1;
        }
        if (!first) {
            break;
        }
    }
    return 0;
}

/**
 * @brief Compares wide memory including embedded nulls.
 * @param left First input.
 * @param right Second input.
 * @param count Number of wide characters.
 * @return Negative, zero or positive according to the first difference.
 */
extern "C" int wmemcmp(const wchar_t* left, const wchar_t* right, size_t count) noexcept {
    for (size_t i = 0; i < count; ++i) {
        const auto first  = left[i];
        const auto second = right[i];
        if (first != second) {
            return first < second ? -1 : 1;
        }
    }
    return 0;
}

/**
 * @brief Compares wide strings ignoring case.
 * @param left First input.
 * @param right Second input.
 * @return Negative, zero or positive according to the first difference.
 */
extern "C" int wcscasecmp(const wchar_t* left, const wchar_t* right) noexcept {
    return wcsncasecmp(left, right, SIZE_MAX);
}

/**
 * @brief Compares wide strings ignoring case.
 * @param left First input.
 * @param right Second input.
 * @param limit Maximum number of wide characters to examine.
 * @return Negative, zero or positive according to the first difference.
 */
extern "C" int wcsncasecmp(const wchar_t* left, const wchar_t* right, size_t limit) noexcept {
    for (size_t i = 0; i < limit; ++i) {
        const auto first  = static_cast<wchar_t>(towlower(left[i]));
        const auto second = static_cast<wchar_t>(towlower(right[i]));
        if (first != second) {
            return first < second ? -1 : 1;
        }
        if (!first) {
            break;
        }
    }
    return 0;
}

/**
 * @brief Compares strings in native collation order.
 * @param left First input.
 * @param right Second input.
 * @return Negative, zero or positive according to the first difference.
 */
extern "C" int wcscoll(const wchar_t* left, const wchar_t* right) noexcept {
    return wcsncmp(left, right, SIZE_MAX);
}

/**
 * @brief Copies a wide string including the terminator.
 * @param output Destination array.
 * @param source Source array.
 * @return First null or one past the written array.
 */
extern "C" wchar_t* wcpcpy(wchar_t* output, const wchar_t* source) noexcept {
    const auto length = wcslen(source);
    wmemcpy(output, source, length);
    output[length] = 0;
    return output + length;
}

/**
 * @brief Copies a wide string and pads any remaining elements with nulls.
 * @param output Destination array.
 * @param source Source array.
 * @param count Number of wide characters.
 * @return First null or one past the written array.
 */
extern "C" wchar_t* wcpncpy(wchar_t* output, const wchar_t* source, size_t count) noexcept {
    const auto length = wcsnlen(source, count);
    wmemcpy(output, source, length);
    wmemset(output + length, 0, count - length);
    return output + length;
}

/**
 * @brief Copies a wide string including the terminator.
 * @param output Destination array.
 * @param source Source array.
 * @return The destination.
 */
extern "C" wchar_t* wcscpy(wchar_t* output, const wchar_t* source) noexcept {
    const auto length = wcslen(source);
    wmemcpy(output, source, length);
    output[length] = 0;
    return output;
}

/**
 * @brief Copies a wide string and pads any remaining elements with nulls.
 * @param output Destination array.
 * @param source Source array.
 * @param count Number of wide characters.
 * @return The destination.
 */
extern "C" wchar_t* wcsncpy(wchar_t* output, const wchar_t* source, size_t count) noexcept {
    const auto length = wcsnlen(source, count);
    wmemcpy(output, source, length);
    wmemset(output + length, 0, count - length);
    return output;
}

/**
 * @brief Appends the complete source string.
 * @param output Destination array.
 * @param source Source array.
 * @return The destination.
 */
extern "C" wchar_t* wcscat(wchar_t* output, const wchar_t* source) noexcept {
    wcscpy(output + wcslen(output), source);
    return output;
}

/**
 * @brief Appends at most limit characters and terminates the result.
 * @param output Destination array.
 * @param source Source array.
 * @param limit Maximum number of wide characters to examine.
 * @return The destination.
 */
extern "C" wchar_t* wcsncat(wchar_t* output, const wchar_t* source, size_t limit) noexcept {
    const auto length = wcsnlen(source, limit);
    auto*      end    = output + wcslen(output);
    wmemcpy(end, source, length);
    end[length] = 0;
    return output;
}

/**
 * @brief Copies as much as fits and terminates a nonempty destination.
 * @param output Destination array.
 * @param source Source array.
 * @param capacity Destination capacity in wide characters including the terminator.
 * @return Full source length, excluding the terminator.
 */
extern "C" size_t wcslcpy(wchar_t* output, const wchar_t* source, size_t capacity) noexcept {
    const auto length = wcslen(source);
    if (capacity) {
        const auto copied = length < capacity ? length : capacity - 1;
        wmemcpy(output, source, copied);
        output[copied] = 0;
    }
    return length;
}

/**
 * @brief Appends within the total capacity of a bounded string.
 * @param output Destination array.
 * @param source Source array.
 * @param capacity Destination capacity in wide characters including the terminator.
 * @return Attempted length using the bounded initial destination length.
 */
extern "C" size_t wcslcat(wchar_t* output, const wchar_t* source, size_t capacity) noexcept {
    const auto used = wcsnlen(output, capacity);
    if (used == capacity) {
        return used + wcslen(source);
    }
    return used + wcslcpy(output + used, source, capacity - used);
}

/**
 * @brief Duplicates a wide string in owned storage.
 * @param text Input wide string.
 * @return A copy for free, or null with ENOMEM.
 */
extern "C" wchar_t* wcsdup(const wchar_t* text) noexcept {
    const auto length = wcslen(text);
    if (length >= SIZE_MAX / sizeof(wchar_t)) {
        errno = ENOMEM;
        return nullptr;
    }
    auto* result = static_cast<wchar_t*>(malloc((length + 1) * sizeof(wchar_t)));
    return result ? wmemcpy(result, text, length + 1) : nullptr;
}

/**
 * @brief Forms a character-order sort key in either native locale.
 * @param output Destination array.
 * @param source Source array.
 * @param capacity Destination capacity in wide characters including the terminator.
 * @return Required length excluding the terminator.
 */
extern "C" size_t wcsxfrm(wchar_t* output, const wchar_t* source, size_t capacity) noexcept {
    return wcslcpy(output, source, capacity);
}

/**
 * @brief Finds a character including the terminator.
 * @param text Input wide string.
 * @param value Character value.
 * @return First occurrence or null.
 */
extern "C" wchar_t* wcschr(const wchar_t* text, wchar_t value) noexcept {
    while (*text != value) {
        if (!*text) {
            return nullptr;
        }
        ++text;
    }
    return const_cast<wchar_t*>(text);
}

/**
 * @brief Finds the last occurrence including the terminator.
 * @param text Input wide string.
 * @param value Character value.
 * @return Last occurrence or null.
 */
extern "C" wchar_t* wcsrchr(const wchar_t* text, wchar_t value) noexcept {
    const wchar_t* last = nullptr;
    do {
        if (*text == value) {
            last = text;
        }
    } while (*text++);
    return const_cast<wchar_t*>(last);
}

/**
 * @brief Counts leading characters within the set.
 * @param text Input wide string.
 * @param characters Set of characters to test.
 * @return Matching prefix length.
 */
extern "C" size_t wcsspn(const wchar_t* text, const wchar_t* characters) noexcept {
    size_t offset = 0;
    while (text[offset] && wcschr(characters, text[offset])) {
        ++offset;
    }
    return offset;
}

/**
 * @brief Counts leading characters outside the set.
 * @param text Input wide string.
 * @param characters Set of characters to test.
 * @return Matching prefix length.
 */
extern "C" size_t wcscspn(const wchar_t* text, const wchar_t* characters) noexcept {
    size_t offset = 0;
    while (text[offset] && !wcschr(characters, text[offset])) {
        ++offset;
    }
    return offset;
}

/**
 * @brief Searches for any character in a set.
 * @param text Input wide string.
 * @param characters Set of characters to test.
 * @return First matching position or null.
 */
extern "C" wchar_t* wcspbrk(const wchar_t* text, const wchar_t* characters) noexcept {
    text += wcscspn(text, characters);
    return *text ? const_cast<wchar_t*>(text) : nullptr;
}

/**
 * @brief Locates a wide substring.
 * @param text Input wide string.
 * @param pattern Substring sought.
 * @return First match, the start for an empty pattern or null.
 */
extern "C" wchar_t* wcsstr(const wchar_t* text, const wchar_t* pattern) noexcept {
    const auto length = wcslen(pattern);
    if (!length) {
        return const_cast<wchar_t*>(text);
    }
    while ((text = wcschr(text, *pattern))) {
        if (!wcsncmp(text, pattern, length)) {
            return const_cast<wchar_t*>(text);
        }
        ++text;
    }
    return nullptr;
}

/**
 * @brief Splits a writable string using caller-owned continuation state.
 * @param text New input, or null to continue.
 * @param characters Set of characters to test.
 * @param state Next position retained across calls.
 * @return Next token or null when exhausted.
 */
extern "C" wchar_t* wcstok(wchar_t* text, const wchar_t* characters, wchar_t** state) noexcept {
    auto* cursor = text ? text : *state;
    if (!cursor) {
        return nullptr;
    }
    cursor += wcsspn(cursor, characters);
    if (!*cursor) {
        *state = nullptr;
        return nullptr;
    }
    auto* end = cursor + wcscspn(cursor, characters);
    *state    = *end ? end + 1 : nullptr;
    *end      = 0;
    return cursor;
}

/**
 * @brief Parses a long integer from a wide string.
 * @param text Input wide string.
 * @param end Optional position of first unconsumed character.
 * @param base Radix from 2 to 36 or zero for detection.
 * @return Value or saturated limit with ERANGE.
 */
extern "C" long wcstol(const wchar_t* text, wchar_t** end, int base) noexcept {
    return XOS::MiniOS::Detail::ParseInteger<long, unsigned long>(text, end, base);
}

/**
 * @brief Parses a unsigned long integer from a wide string.
 * @param text Input wide string.
 * @param end Optional position of first unconsumed character.
 * @param base Radix from 2 to 36 or zero for detection.
 * @return Value or saturated limit with ERANGE.
 */
extern "C" unsigned long wcstoul(const wchar_t* text, wchar_t** end, int base) noexcept {
    return XOS::MiniOS::Detail::ParseInteger<unsigned long, unsigned long>(text, end, base);
}

/**
 * @brief Parses a long long integer from a wide string.
 * @param text Input wide string.
 * @param end Optional position of first unconsumed character.
 * @param base Radix from 2 to 36 or zero for detection.
 * @return Value or saturated limit with ERANGE.
 */
extern "C" long long wcstoll(const wchar_t* text, wchar_t** end, int base) noexcept {
    return XOS::MiniOS::Detail::ParseInteger<long long, unsigned long long>(text, end, base);
}

/**
 * @brief Parses a unsigned long long integer from a wide string.
 * @param text Input wide string.
 * @param end Optional position of first unconsumed character.
 * @param base Radix from 2 to 36 or zero for detection.
 * @return Value or saturated limit with ERANGE.
 */
extern "C" unsigned long long wcstoull(const wchar_t* text, wchar_t** end, int base) noexcept {
    return XOS::MiniOS::Detail::ParseInteger<unsigned long long, unsigned long long>(
        text, end, base);
}

/**
 * @brief Measures one character in terminal columns.
 * @param value Character value.
 * @return Column count, zero for NUL or -1 for nonprinting input.
 */
extern "C" int wcwidth(wchar_t value) noexcept {
    if (!value) {
        return 0;
    }
    if (!iswprint(value)) {
        return -1;
    }
    const auto code = static_cast<uint32_t>(value);
    if ((code >= 0x300 && code <= 0x36f) || (code >= 0xfe00 && code <= 0xfe0f) ||
        (code >= 0x200b && code <= 0x200f)) {
        return 0;
    }
    if ((code >= 0x1100 && code <= 0x115f) ||
        (code >= 0x2e80 && code <= 0xa4cf && code != 0x303f) ||
        (code >= 0xac00 && code <= 0xd7a3) || (code >= 0xf900 && code <= 0xfaff) ||
        (code >= 0xff01 && code <= 0xff60) || (code >= 0x1f300 && code <= 0x1faff) ||
        (code >= 0x20000 && code <= 0x3fffd)) {
        return 2;
    }
    return 1;
}

/**
 * @brief Totals terminal columns without reading past a bounded string.
 * @param text Input wide string.
 * @param limit Maximum number of wide characters to examine.
 * @return Column count or -1 if a character is nonprinting or the sum overflows.
 */
extern "C" int wcswidth(const wchar_t* text, size_t limit) noexcept {
    int width = 0;
    for (size_t i = 0; i < limit && text[i]; ++i) {
        const auto part = wcwidth(text[i]);
        if (part < 0 || width > INT_MAX - part) {
            return -1;
        }
        width += part;
    }
    return width;
}

#if MINIOS_MODULE_locale
/**
 * @brief Compares wide strings ignoring case.
 * @param left First input.
 * @param right Second input.
 * @param locale Explicit locale borrowed for this operation.
 * @return Negative, zero or positive according to the first difference.
 */
extern "C" int wcscasecmp_l(const wchar_t* left, const wchar_t* right, locale_t locale) noexcept {
    return wcsncasecmp_l(left, right, SIZE_MAX, locale);
}

/**
 * @brief Compares wide strings ignoring case.
 * @param left First input.
 * @param right Second input.
 * @param limit Maximum number of wide characters to examine.
 * @param locale Explicit locale borrowed for this operation.
 * @return Negative, zero or positive according to the first difference.
 */
extern "C" int
wcsncasecmp_l(const wchar_t* left, const wchar_t* right, size_t limit, locale_t locale) noexcept {
    for (size_t i = 0; i < limit; ++i) {
        const auto first  = static_cast<wchar_t>(towlower_l(left[i], locale));
        const auto second = static_cast<wchar_t>(towlower_l(right[i], locale));
        if (first != second) {
            return first < second ? -1 : 1;
        }
        if (!first) {
            break;
        }
    }
    return 0;
}

/**
 * @brief Compares strings in native collation order.
 * @param left First input.
 * @param right Second input.
 * @param locale Explicit locale borrowed for this operation.
 * @return Negative, zero or positive according to the first difference.
 */
extern "C" int wcscoll_l(const wchar_t* left, const wchar_t* right, locale_t locale) noexcept {
    static_cast<void>(locale);
    return wcsncmp(left, right, SIZE_MAX);
}

/**
 * @brief Forms a character-order sort key in either native locale.
 * @param output Destination array.
 * @param source Source array.
 * @param capacity Destination capacity in wide characters including the terminator.
 * @param locale Explicit locale borrowed for this operation.
 * @return Required length excluding the terminator.
 */
extern "C" size_t
wcsxfrm_l(wchar_t* output, const wchar_t* source, size_t capacity, locale_t locale) noexcept {
    static_cast<void>(locale);
    return wcslcpy(output, source, capacity);
}
#endif
