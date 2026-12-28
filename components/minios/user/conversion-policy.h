/**
 * @file conversion-policy.h
 * @brief Distinguishes malformed input from valid characters missing in the target.
 */

#ifndef MINIOS_USER_CONVERSION_POLICY_H
#define MINIOS_USER_CONVERSION_POLICY_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Policy selected once when parsing the output codeset name.
 */
enum class ConversionPolicy : unsigned char {
    /**
     * @brief Substitute a question mark for a non-identical character.
     */
    REPLACE,

    /**
     * @brief Use a printable approximation before falling back to replacement.
     */
    TRANSLITERATE,

    /**
     * @brief Drop unrepresentable characters, reporting malformed input.
     */
    DISCARD,

    /**
     * @brief Drop both malformed input and unrepresentable characters.
     */
    IGNORE
};

}  // namespace XOS::MiniOS::Detail

#endif
