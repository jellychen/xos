/**
 * @file ascii.h
 * @brief Provides locale-independent operations on ASCII protocol text.
 */

#ifndef COMMON_STRINGS_ASCII_H
#define COMMON_STRINGS_ASCII_H

#include <algorithm>
#include <span>
#include <string>
#include <string_view>

namespace XOS::Common {

/**
 * @brief Convert an ASCII uppercase letter to lowercase.
 * @param value Byte from an ASCII-compatible string.
 * @return Folded letter, or the original byte outside A–Z.
 */
[[nodiscard]] constexpr char LowerAscii(char value) noexcept {
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value + ('a' - 'A')) : value;
}

/**
 * @brief Convert an ASCII lowercase letter to uppercase.
 * @param value Byte from an ASCII-compatible string.
 * @return Folded letter, or the original byte outside a–z.
 */
[[nodiscard]] constexpr char UpperAscii(char value) noexcept {
    return value >= 'a' && value <= 'z' ? static_cast<char>(value - ('a' - 'A')) : value;
}

/**
 * @brief Check whether a string consists of ASCII bytes.
 * @param text Borrowed source bytes.
 * @return True if all bytes are less than 128, including for empty input.
 */
[[nodiscard]] constexpr bool IsAscii(std::string_view text) noexcept {
    return std::all_of(text.begin(), text.end(), [](unsigned char byte) { return byte < 0x80; });
}

/**
 * @brief Check for a nonempty string of ASCII letters.
 * @param text Borrowed source bytes.
 * @return True when every byte is A–Z or a–z.
 */
[[nodiscard]] constexpr bool IsAsciiAlpha(std::string_view text) noexcept {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char byte) {
        return LowerAscii(byte) != UpperAscii(byte);
    });
}

/**
 * @brief Check for a nonempty string of ASCII decimal digits.
 * @param text Borrowed source bytes.
 * @return True when every byte is 0–9.
 */
[[nodiscard]] constexpr bool IsAsciiDigit(std::string_view text) noexcept {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char byte) {
        return byte >= '0' && byte <= '9';
    });
}

/**
 * @brief Check for a nonempty string of ASCII letters and digits.
 * @param text Borrowed source bytes.
 * @return True when every byte is a letter or decimal digit.
 */
[[nodiscard]] constexpr bool IsAsciiAlnum(std::string_view text) noexcept {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char byte) {
        return (byte >= '0' && byte <= '9') || LowerAscii(byte) != UpperAscii(byte);
    });
}

/**
 * @brief Classify ASCII whitespace used in text formats and protocols.
 * @param value Byte to classify.
 * @return True for space, tab, line feed, vertical tab, form feed or carriage return.
 */
[[nodiscard]] constexpr bool IsAsciiWhitespace(char value) noexcept {
    return value == ' ' || (value >= '\t' && value <= '\r');
}

/**
 * @brief Check for a nonempty string of ASCII whitespace.
 * @param text Borrowed source bytes.
 * @return True when every byte is ASCII whitespace.
 */
[[nodiscard]] constexpr bool IsAsciiSpace(std::string_view text) noexcept {
    return !text.empty() && std::all_of(text.begin(), text.end(), IsAsciiWhitespace);
}

/**
 * @brief Classify ASCII control bytes.
 * @param value Byte to classify.
 * @return True for bytes 0–31 and 127.
 */
[[nodiscard]] constexpr bool IsAsciiControl(unsigned char value) noexcept {
    return value < 0x20 || value == 0x7f;
}

/**
 * @brief Compare byte strings using ASCII case folding.
 * @param first First borrowed string.
 * @param second Second borrowed string.
 * @return True if the strings match after folding A–Z.
 */
[[nodiscard]] constexpr bool EqualsIgnoreAsciiCase(
    std::string_view first,
    std::string_view second) noexcept {
    return std::equal(first.begin(), first.end(), second.begin(), second.end(), [](char a, char b) {
        return LowerAscii(a) == LowerAscii(b);
    });
}

/**
 * @brief Remove leading and trailing ASCII whitespace from a view.
 * @param text Borrowed string whose backing storage must outlive the result.
 * @return View of the unpadded text.
 */
[[nodiscard]] constexpr std::string_view TrimAsciiWhitespace(std::string_view text) noexcept {
    // Clear the leading range first so an all-whitespace input has no suffix to inspect.
    while (!text.empty() && IsAsciiWhitespace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && IsAsciiWhitespace(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

/**
 * @brief Check that at least one ASCII letter is present and all ASCII letters are lowercase.
 * @param text Borrowed source bytes. Uncased bytes are ignored.
 * @return True when the ASCII lowercase predicate is satisfied.
 */
[[nodiscard]] bool IsAsciiLower(std::string_view text) noexcept;

/**
 * @brief Check that at least one ASCII letter is present and all ASCII letters are uppercase.
 * @param text Borrowed source bytes. Uncased bytes are ignored.
 * @return True when the ASCII uppercase predicate is satisfied.
 */
[[nodiscard]] bool IsAsciiUpper(std::string_view text) noexcept;

/**
 * @brief Check for ASCII title case, restarting a word at any uncased byte.
 * @param text Borrowed source bytes.
 * @return True when title rules are satisfied and at least one ASCII letter is present.
 */
[[nodiscard]] bool IsAsciiTitle(std::string_view text) noexcept;

/**
 * @brief Lowercase ASCII letters in caller-owned writable storage.
 * @param text Writable bytes. All non-ASCII bytes remain byte-for-byte identical.
 */
void LowerAsciiInPlace(std::span<char> text) noexcept;

/**
 * @brief Uppercase ASCII letters in caller-owned writable storage.
 * @param text Writable bytes. All non-ASCII bytes remain byte-for-byte identical.
 */
void UpperAsciiInPlace(std::span<char> text) noexcept;

/**
 * @brief Produce a lowercase ASCII copy.
 * @param text Borrowed source bytes.
 * @return Owned string with uppercase ASCII letters folded.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
[[nodiscard]] std::string ToLowerAscii(std::string_view text);

/**
 * @brief Produce an uppercase ASCII copy.
 * @param text Borrowed source bytes.
 * @return Owned string with lowercase ASCII letters folded.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
[[nodiscard]] std::string ToUpperAscii(std::string_view text);

/**
 * @brief Uppercase the first byte if it is an ASCII letter and lowercase the rest.
 * @param text Borrowed source bytes.
 * @return Owned capitalized string.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
[[nodiscard]] std::string CapitalizeAscii(std::string_view text);

/**
 * @brief Capitalize the first ASCII letter in each run and lowercase subsequent letters.
 * @param text Borrowed source bytes. Uncased bytes separate words.
 * @return Owned title-cased string.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
[[nodiscard]] std::string TitleAscii(std::string_view text);

/**
 * @brief Swap uppercase and lowercase ASCII letters.
 * @param text Borrowed source bytes.
 * @return Owned result with uncased bytes preserved.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
[[nodiscard]] std::string SwapAsciiCase(std::string_view text);

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_ASCII_H
