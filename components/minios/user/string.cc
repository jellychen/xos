/**
 * @file string.cc
 * @brief Freestanding byte operations and C locale string processing.
 */

#include "user/include/string.h"
#include "user/include/strings.h"
#if defined(__aarch64__)
#include "user/include/stdlib.h"
#endif

#include <stdint.h>

namespace {

/**
 * @brief Computes one maximal suffix and its local period for two-way matching.
 * @param pattern Pattern of at least two bytes.
 * @param length Number of pattern bytes.
 * @param descending Selects the reversed alphabet order.
 * @param period Receives the suffix repetition distance.
 * @return Starting index of the maximal suffix.
 */
size_t
Suffix(const unsigned char* pattern, size_t length, bool descending, size_t& period) noexcept {
    /*
     * Each candidate either advances past a discarded prefix or replaces
     * the current suffix. Use zero-based offsets to avoid a negative sentinel.
     */
    size_t start     = 0;
    size_t candidate = 1;
    size_t matched   = 0;
    period           = 1;
    while (matched < length - candidate) {
        const unsigned char a = pattern[start + matched];
        const unsigned char b = pattern[candidate + matched];
        if (a == b) {
            if (++matched == period) {
                candidate += period;
                matched = 0;
            }
        } else if ((a < b) != descending) {
            start   = candidate++;
            matched = 0;
            period  = 1;
        } else {
            candidate += matched + 1;
            matched = 0;
            period  = candidate - start;
        }
    }
    return start;
}

/**
 * @brief Maps one uppercase ASCII letter to lowercase in the C locale.
 * @param byte Unsigned input byte.
 * @return Folded letter or unchanged input.
 */
constexpr unsigned char Fold(unsigned char byte) noexcept {
    return byte >= 'A' && byte <= 'Z' ? byte + ('a' - 'A') : byte;
}

/**
 * @brief Compares bounded strings with optional C locale case folding.
 * @param left First byte sequence.
 * @param right Second byte sequence.
 * @param count Maximum pairs to inspect.
 * @return Difference of the first unequal pair or zero.
 */
template <bool IgnoreCase>
int Compare(const char* left, const char* right, size_t count) noexcept {
    for (size_t i = 0; i < count; ++i) {
        auto a = static_cast<unsigned char>(left[i]);
        auto b = static_cast<unsigned char>(right[i]);
        if constexpr (IgnoreCase) {
            a = Fold(a);
            b = Fold(b);
        }
        if (!a || a != b) {
            return a - b;
        }
    }
    return 0;
}

/**
 * @brief Tests prefix membership using a fixed 256-bit byte set.
 * @param text Terminated input string.
 * @param set Terminated membership list.
 * @param accepted True to count set members, false to count nonmembers.
 * @return Number of consecutive matching bytes.
 */
size_t Span(const char* text, const char* set, bool accepted) noexcept {
    unsigned bits[8]{};
    while (*set) {
        const auto byte = static_cast<unsigned char>(*set++);
        bits[byte >> 5] |= 1U << (byte & 31);
    }

    size_t count = 0;
    while (text[count]) {
        const auto byte = static_cast<unsigned char>(text[count]);
        if (((bits[byte >> 5] >> (byte & 31)) & 1U) != static_cast<unsigned>(accepted)) {
            break;
        }
        ++count;
    }
    return count;
}

}  // namespace

/**
 * @brief Copies possibly overlapping byte ranges.
 * @param destination Writable byte range.
 * @param source Readable byte range.
 * @param count Number of bytes.
 * @return Original destination.
 */
extern "C" void* memmove(void* destination, const void* source, size_t count) noexcept {
    if (!count || destination == source) {
        return destination;
    }
    const auto out = reinterpret_cast<uintptr_t>(destination);
    const auto in  = reinterpret_cast<uintptr_t>(source);
    if ((out > in ? out - in : in - out) >= count) {
        return memcpy(destination, source, count);
    }

    /*
     * Traverse away from unread source bytes. Neither overlapping branch
     * can call memcpy, even when a compiler recognizes the copy loop.
     */
    auto*       output = static_cast<volatile unsigned char*>(destination);
    const auto* input  = static_cast<const unsigned char*>(source);
    if (out < in) {
        for (size_t i = 0; i < count; ++i) {
            output[i] = input[i];
        }
    } else {
        while (count) {
            --count;
            output[count] = input[count];
        }
    }
    return destination;
}

/**
 * @brief Copies disjoint ranges through the first matching byte.
 * @param destination Writable byte range.
 * @param source Readable byte range.
 * @param value Stop byte.
 * @param count Maximum number of bytes.
 * @return Pointer past the copied match or null if absent.
 */
extern "C" void* memccpy(void* destination, const void* source, int value, size_t count) noexcept {
    const auto* input  = static_cast<const unsigned char*>(source);
    auto*       output = static_cast<unsigned char*>(destination);
    for (size_t i = 0; i < count; ++i) {
        output[i] = input[i];
        if (input[i] == static_cast<unsigned char>(value)) {
            return output + i + 1;
        }
    }
    return nullptr;
}

/**
 * @brief Finds a byte in a bounded buffer.
 * @param data Readable input bytes.
 * @param value Byte to locate.
 * @param count Number of bytes.
 * @return Borrowed match or null.
 */
extern "C" void* memchr(const void* data, int value, size_t count) noexcept {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < count; ++i) {
        if (bytes[i] == static_cast<unsigned char>(value)) {
            return const_cast<unsigned char*>(bytes + i);
        }
    }
    return nullptr;
}

/**
 * @brief Compares two ranges in unsigned byte order.
 * @param left First byte range.
 * @param right Second byte range.
 * @param count Number of bytes.
 * @return First differing byte difference or zero.
 */
extern "C" int memcmp(const void* left, const void* right, size_t count) noexcept {
    const auto* a = static_cast<const unsigned char*>(left);
    const auto* b = static_cast<const unsigned char*>(right);
    for (size_t i = 0; i < count; ++i) {
        if (a[i] != b[i]) {
            return a[i] - b[i];
        }
    }
    return 0;
}

/**
 * @brief Locates the first occurrence of a binary sequence.
 * @param data Readable search range.
 * @param size Available bytes.
 * @param needle Byte pattern.
 * @param length Pattern bytes.
 * @return Borrowed match, data for an empty pattern or null.
 */
extern "C" void* memmem(const void* data, size_t size, const void* needle, size_t length) noexcept {
    if (!length) {
        return const_cast<void*>(data);
    }
    if (length > size) {
        return nullptr;
    }
    const auto* input   = static_cast<const unsigned char*>(data);
    const auto* pattern = static_cast<const unsigned char*>(needle);
    if (length == 1) {
        return memchr(input, *pattern, size);
    }

    /*
     * Two-way matching uses the later of two maximal suffixes to split the
     * pattern. A periodic match can reuse its overlap after shifting.
     */
    size_t       forward, reverse;
    const size_t low     = Suffix(pattern, length, false, forward);
    const size_t high    = Suffix(pattern, length, true, reverse);
    const size_t split   = low > high ? low : high;
    size_t       shift   = low > high ? forward : reverse;
    size_t       overlap = 0;
    if (shift <= length - split && !memcmp(pattern, pattern + shift, split)) {
        overlap = length - shift;
    } else {
        shift = split > length - split ? split : length - split + 1;
    }

    size_t known  = 0;
    size_t offset = 0;
    while (offset <= size - length) {
        size_t i = split > known ? split : known;
        while (i < length && pattern[i] == input[offset + i]) {
            ++i;
        }
        if (i < length) {
            offset += i - split + 1;
            known = 0;
            continue;
        }

        /*
         * Verify the left half backwards, skipping the prefix already
         * proved equal by the preceding full right-half comparison.
         */
        i = split;
        while (i > known && pattern[i - 1] == input[offset + i - 1]) {
            --i;
        }
        if (i <= known) {
            return const_cast<unsigned char*>(input + offset);
        }
        offset += shift;
        known = overlap;
    }
    return nullptr;
}

/**
 * @brief Measures a bounded string without reading beyond its limit.
 * @param text Readable bytes up to the first NUL or count.
 * @param count Maximum bytes to inspect.
 * @return Length excluding NUL or count.
 */
extern "C" size_t strnlen(const char* text, size_t count) noexcept {
    size_t length = 0;
    while (length < count && text[length]) {
        ++length;
    }
    return length;
}

/**
 * @brief Measures a string.
 * @param text NUL-terminated byte string.
 * @return Bytes preceding its terminator.
 */
extern "C" size_t strlen(const char* text) noexcept {
    return strnlen(text, SIZE_MAX);
}

/**
 * @brief Compares bounded strings in unsigned byte order.
 * @param left First string.
 * @param right Second string.
 * @param count Maximum bytes to inspect.
 * @return Negative, zero or positive according to lexical order.
 */
extern "C" int strncmp(const char* left, const char* right, size_t count) noexcept {
    return Compare<false>(left, right, count);
}

/**
 * @brief Compares strings in unsigned byte order.
 * @param left First string.
 * @param right Second string.
 * @return Negative, zero or positive according to lexical order.
 */
extern "C" int strcmp(const char* left, const char* right) noexcept {
    return Compare<false>(left, right, SIZE_MAX);
}

/**
 * @brief Compares bounded strings with ASCII case folding.
 * @param left First string.
 * @param right Second string.
 * @param count Maximum bytes to inspect.
 * @return Negative, zero or positive according to lexical order.
 */
extern "C" int strncasecmp(const char* left, const char* right, size_t count) noexcept {
    return Compare<true>(left, right, count);
}

/**
 * @brief Compares strings with ASCII case folding.
 * @param left First string.
 * @param right Second string.
 * @return Negative, zero or positive according to lexical order.
 */
extern "C" int strcasecmp(const char* left, const char* right) noexcept {
    return Compare<true>(left, right, SIZE_MAX);
}

/**
 * @brief Searches for the first matching byte including the terminator.
 * @param text NUL-terminated byte string.
 * @param value Byte to locate.
 * @return Borrowed match or null.
 */
extern "C" char* strchr(const char* text, int value) noexcept {
    const char* found = nullptr;
    do {
        if (*text == static_cast<char>(value)) {
            found = text;
            break;
        }
    } while (*text++);
    return const_cast<char*>(found);
}

/**
 * @brief Searches for the last matching byte including the terminator.
 * @param text NUL-terminated byte string.
 * @param value Byte to locate.
 * @return Borrowed match or null.
 */
extern "C" char* strrchr(const char* text, int value) noexcept {
    const char* found = nullptr;
    do {
        if (*text == static_cast<char>(value)) {
            found = text;
        }
    } while (*text++);
    return const_cast<char*>(found);
}

/**
 * @brief Finds the first matching substring.
 * @param text NUL-terminated byte string.
 * @param needle NUL-terminated pattern.
 * @return Borrowed match or null.
 */
extern "C" char* strstr(const char* text, const char* needle) noexcept {
    if (!*needle) {
        return const_cast<char*>(text);
    }
    return static_cast<char*>(memmem(text, strlen(text), needle, strlen(needle)));
}

/**
 * @brief Copies a string including the terminator.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @return Pointer to the written terminator.
 */
extern "C" char* stpcpy(char* destination, const char* source) noexcept {
    while ((*destination = *source) != 0) {
        ++destination;
        ++source;
    }
    return destination;
}

/**
 * @brief Copies a string including the terminator.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @return Original destination.
 */
extern "C" char* strcpy(char* destination, const char* source) noexcept {
    stpcpy(destination, source);
    return destination;
}

/**
 * @brief Copies a bounded string and zero-pads the unused suffix.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @param count Width of the output field in bytes.
 * @return First NUL or one past the field.
 */
extern "C" char* stpncpy(char* destination, const char* source, size_t count) noexcept {
    const size_t length = strnlen(source, count);
    memcpy(destination, source, length);
    if (length < count) {
        memset(destination + length, 0, count - length);
    }
    return destination + length;
}

/**
 * @brief Copies a bounded string and zero-pads the unused suffix.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @param count Width of the output field in bytes.
 * @return Original destination.
 */
extern "C" char* strncpy(char* destination, const char* source, size_t count) noexcept {
    stpncpy(destination, source, count);
    return destination;
}

/**
 * @brief Appends a string to a terminated destination.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @return Original destination.
 */
extern "C" char* strcat(char* destination, const char* source) noexcept {
    stpcpy(destination + strlen(destination), source);
    return destination;
}

/**
 * @brief Appends a bounded field followed by a terminator.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @param count Maximum source bytes to append.
 * @return Original destination.
 */
extern "C" char* strncat(char* destination, const char* source, size_t count) noexcept {
    char*        tail   = destination + strlen(destination);
    const size_t length = strnlen(source, count);
    memcpy(tail, source, length);
    tail[length] = 0;
    return destination;
}

/**
 * @brief Copies and terminates whenever space is available.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @param capacity Destination size including the terminator.
 * @return Attempted length excluding the terminator.
 */
extern "C" size_t strlcpy(char* destination, const char* source, size_t capacity) noexcept {
    const size_t length = strlen(source);
    if (capacity) {
        const size_t copied = length < capacity ? length : capacity - 1;
        memcpy(destination, source, copied);
        destination[copied] = 0;
    }
    return length;
}

/**
 * @brief Appends within the total destination capacity.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @param capacity Destination size including the terminator.
 * @return Attempted length excluding the terminator.
 */
extern "C" size_t strlcat(char* destination, const char* source, size_t capacity) noexcept {
    const size_t used = strnlen(destination, capacity);
    if (used == capacity) {
        return used + strlen(source);
    }
    return used + strlcpy(destination + used, source, capacity - used);
}

/**
 * @brief Counts a prefix of bytes inside the specified set.
 * @param text NUL-terminated byte string.
 * @param set NUL-terminated list of bytes.
 * @return Matching prefix length.
 */
extern "C" size_t strspn(const char* text, const char* set) noexcept {
    return Span(text, set, true);
}

/**
 * @brief Counts a prefix of bytes outside the specified set.
 * @param text NUL-terminated byte string.
 * @param set NUL-terminated list of bytes.
 * @return Matching prefix length.
 */
extern "C" size_t strcspn(const char* text, const char* set) noexcept {
    return Span(text, set, false);
}

/**
 * @brief Finds the first input byte from a set.
 * @param text NUL-terminated byte string.
 * @param set NUL-terminated list of bytes.
 * @return Borrowed match or null.
 */
extern "C" char* strpbrk(const char* text, const char* set) noexcept {
    const char* match = text + strcspn(text, set);
    return *match ? const_cast<char*>(match) : nullptr;
}

/**
 * @brief Splits a mutable string using caller-owned continuation state.
 * @param text New string or null to continue.
 * @param separators Set of delimiter bytes for this call.
 * @param state Private cursor retained by the caller.
 * @return Next nonempty token or null at end.
 */
extern "C" char* strtok_r(char* text, const char* separators, char** state) noexcept {
    char* next = text ? text : *state;
    if (!next) {
        return nullptr;
    }
    next += strspn(next, separators);
    if (!*next) {
        *state = nullptr;
        return nullptr;
    }
    char* end = next + strcspn(next, separators);
    if (*end) {
        *end++ = 0;
    }
    *state = end;
    return next;
}

/**
 * @brief Splits a string using a single process cursor. Serialize concurrent calls.
 * @param text New mutable string or null to continue.
 * @param separators Set of delimiter bytes.
 * @return Borrowed token or null.
 */
extern "C" char* strtok(char* text, const char* separators) noexcept {
    static constinit char* cursor = nullptr;
    return strtok_r(text, separators, &cursor);
}

/**
 * @brief Compares strings in the native C locale.
 * @param left First string.
 * @param right Second string.
 * @return Sign of the collation difference.
 */
extern "C" int strcoll(const char* left, const char* right) noexcept {
    return strcmp(left, right);
}

/**
 * @brief Builds the identity collation key for the native C locale.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @param capacity Available bytes, zero for a length query.
 * @return Required key length excluding NUL.
 */
extern "C" size_t strxfrm(char* destination, const char* source, size_t capacity) noexcept {
    return strlcpy(destination, source, capacity);
}

#if defined(__aarch64__)
/**
 * @brief Duplicates a string on the native heap.
 * @param text NUL-terminated byte string.
 * @param count Maximum bytes to inspect.
 * @return Owned terminated copy or null with ENOMEM.
 */
extern "C" char* strndup(const char* text, size_t count) noexcept {
    const size_t length = strnlen(text, count);
    auto*        copy   = static_cast<char*>(malloc(length + 1));
    if (copy) {
        memcpy(copy, text, length);
        copy[length] = 0;
    }
    return copy;
}

/**
 * @brief Duplicates a string on the native heap.
 * @param text NUL-terminated byte string.
 * @return Owned terminated copy or null with ENOMEM.
 */
extern "C" char* strdup(const char* text) noexcept {
    return strndup(text, SIZE_MAX);
}
#endif
