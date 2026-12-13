/**
 * @file text.h
 * @brief Small NUL-terminated string helpers that require no C library.
 */

#ifndef MINIOS_KERNEL_TEXT_H
#define MINIOS_KERNEL_TEXT_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Compares two NUL-terminated strings byte for byte.
 * @param left First string, valid through the call.
 * @param right Second string, valid through the call.
 * @return True when the strings contain the same sequence of bytes.
 */
[[nodiscard]] inline bool MatchesText(const char* left, const char* right) noexcept {
    /*
     * At the first difference or terminator, equality requires matching final bytes.
     */
    while (*left != '\0' && *left == *right) {
        ++left;
        ++right;
    }
    return *left == *right;
}

/**
 * @brief Copies a NUL-terminated string into a prevalidated buffer.
 * @param destination Writable, non-overlapping buffer with room for text and its NUL byte.
 * @param source NUL-terminated text to copy.
 */
inline void CopyText(char* destination, const char* source) noexcept {
    /*
     * Preserve the first terminator so a shorter replacement hides any old suffix.
     */
    for (; *source != '\0'; ++source, ++destination) {
        *destination = *source;
    }
    *destination = '\0';
}

}  // namespace XOS::MiniOS::Detail

#endif
