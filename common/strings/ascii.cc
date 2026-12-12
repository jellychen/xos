/**
 * @file ascii.cc
 * @brief Implements locale-independent ASCII casing and classification.
 */

#include "ascii.h"

#ifndef COMMON_PORTABLE
#include <absl/strings/ascii.h>
#endif

namespace XOS::Common {
namespace {

/**
 * @brief Check a uniform ASCII case while ignoring nonletters.
 * @param text Borrowed source bytes.
 * @param uppercase True when every ASCII letter must be uppercase.
 * @return True if the requested case was seen and the opposite case was absent.
 */
bool MatchesCase(std::string_view text, bool uppercase) noexcept {
    // At least one ASCII letter must satisfy the requested case.
    bool matched = false;
    for (const char byte : text) {
        if (LowerAscii(byte) == UpperAscii(byte)) {
            continue;
        }
        if ((byte == UpperAscii(byte)) != uppercase) {
            return false;
        }
        matched = true;
    }
    return matched;
}

}  // namespace

/**
 * @brief Require lowercase throughout the ASCII letters.
 * @param text Source bytes.
 * @return True when lowercase letters are present and uppercase letters are absent.
 */
bool IsAsciiLower(std::string_view text) noexcept {
    return MatchesCase(text, false);
}

/**
 * @brief Require uppercase throughout the ASCII letters.
 * @param text Source bytes.
 * @return True when uppercase letters are present and lowercase letters are absent.
 */
bool IsAsciiUpper(std::string_view text) noexcept {
    return MatchesCase(text, true);
}

/**
 * @brief Require an uppercase letter at each word boundary and lowercase within a word.
 * @param text Borrowed bytes.
 * @return True when title rules hold and there is at least one letter.
 */
bool IsAsciiTitle(std::string_view text) noexcept {
    // The preceding byte controls the expected case. Counting letters excludes uncased input.
    bool previousCased = false;
    bool hasLetters    = false;
    for (const char byte : text) {
        const bool cased = LowerAscii(byte) != UpperAscii(byte);
        if (cased) {
            const auto expected = previousCased ? LowerAscii(byte) : UpperAscii(byte);
            if (byte != expected) {
                return false;
            }
            hasLetters = true;
        }
        previousCased = cased;
    }
    return hasLetters;
}

/**
 * @brief Fold uppercase ASCII bytes by writing directly to the supplied buffer.
 * @param text Writable byte range.
 */
void LowerAsciiInPlace(std::span<char> text) noexcept {
    std::transform(text.begin(), text.end(), text.begin(), LowerAscii);
}

/**
 * @brief Fold lowercase ASCII bytes by writing directly to the supplied buffer.
 * @param text Writable byte range.
 */
void UpperAsciiInPlace(std::span<char> text) noexcept {
    std::transform(text.begin(), text.end(), text.begin(), UpperAscii);
}

/**
 * @brief Copy once and lowercase in place.
 * @param text Borrowed source bytes.
 * @return Owned lowercase string.
 * @throws std::bad_alloc If copying fails.
 */
std::string ToLowerAscii(std::string_view text) {
#ifdef COMMON_PORTABLE
    std::string result(text);
    LowerAsciiInPlace(result);
    return result;
#else
    return absl::AsciiStrToLower(text);
#endif
}

/**
 * @brief Copy once and uppercase in place.
 * @param text Borrowed source bytes.
 * @return Owned uppercase string.
 * @throws std::bad_alloc If copying fails.
 */
std::string ToUpperAscii(std::string_view text) {
#ifdef COMMON_PORTABLE
    std::string result(text);
    UpperAsciiInPlace(result);
    return result;
#else
    return absl::AsciiStrToUpper(text);
#endif
}

/**
 * @brief Lowercase ASCII text and uppercase its first byte if present.
 * @param text Borrowed source bytes.
 * @return Owned capitalized string.
 * @throws std::bad_alloc If copying fails.
 */
std::string CapitalizeAscii(std::string_view text) {
    auto output = ToLowerAscii(text);
    if (!output.empty()) {
        output.front() = UpperAscii(output.front());
    }
    return output;
}

/**
 * @brief Capitalize ASCII word starts and lowercase the following ASCII letters.
 * @param text Borrowed source bytes.
 * @return Owned title-cased string.
 * @throws std::bad_alloc If copying fails.
 */
std::string TitleAscii(std::string_view text) {
    std::string output(text);
    // Uncased bytes reset the state without changing their value.
    bool previousCased = false;
    for (char& byte : output) {
        const bool cased = LowerAscii(byte) != UpperAscii(byte);
        byte             = previousCased ? LowerAscii(byte) : UpperAscii(byte);
        previousCased    = cased;
    }
    return output;
}

/**
 * @brief Exchange the case of letters while preserving uncased bytes.
 * @param text Borrowed source bytes.
 * @return Owned swapped-case string.
 * @throws std::bad_alloc If copying fails.
 */
std::string SwapAsciiCase(std::string_view text) {
    std::string output(text);
    // Uppercase letters are folded down; lowercase letters are folded up.
    for (char& byte : output) {
        const char lower = LowerAscii(byte);
        byte             = lower == byte ? UpperAscii(byte) : lower;
    }
    return output;
}

}  // namespace XOS::Common
