/**
 * @file ctype.cc
 * @brief Native byte classification without per-process mutable state.
 */

#include "user/include/ctype.h"

/**
 * @brief Tests for uppercase letters.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isupper(int value) noexcept {
    return value >= 'A' && value <= 'Z';
}

/**
 * @brief Tests for lowercase letters.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int islower(int value) noexcept {
    return value >= 'a' && value <= 'z';
}

/**
 * @brief Tests for letters.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isalpha(int value) noexcept {
    return isupper(value) || islower(value);
}

/**
 * @brief Tests for decimal digits.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isdigit(int value) noexcept {
    return value >= '0' && value <= '9';
}

/**
 * @brief Tests for letters and decimal digits.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isalnum(int value) noexcept {
    return isalpha(value) || isdigit(value);
}

/**
 * @brief Tests for horizontal blanks.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isblank(int value) noexcept {
    return value == ' ' || value == '\t';
}

/**
 * @brief Tests for white space.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isspace(int value) noexcept {
    return value == ' ' || (value >= '\t' && value <= '\r');
}

/**
 * @brief Tests for control bytes.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int iscntrl(int value) noexcept {
    return static_cast<unsigned>(value) < 32 || value == 127;
}

/**
 * @brief Tests for visible characters.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isgraph(int value) noexcept {
    return value >= '!' && value <= '~';
}

/**
 * @brief Tests for printable characters.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isprint(int value) noexcept {
    return value >= ' ' && value <= '~';
}

/**
 * @brief Tests for punctuation.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int ispunct(int value) noexcept {
    return isgraph(value) && !isalnum(value);
}

/**
 * @brief Tests for hexadecimal digits.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isxdigit(int value) noexcept {
    return isdigit(value) || (value >= 'A' && value <= 'F') || (value >= 'a' && value <= 'f');
}

/**
 * @brief Converts a letter to lowercase.
 * @param value Unsigned byte or EOF.
 * @return Mapped letter or the original value if unchanged.
 */
extern "C" int tolower(int value) noexcept {
    return isupper(value) ? value + ('a' - 'A') : value;
}

/**
 * @brief Converts a letter to uppercase.
 * @param value Unsigned byte or EOF.
 * @return Mapped letter or the original value if unchanged.
 */
extern "C" int toupper(int value) noexcept {
    return islower(value) ? value - ('a' - 'A') : value;
}
