/**
 * @file name.h
 * @brief Matches UTF-8 font names without locale state or temporary strings.
 */

#ifndef XOS_SYSTEM_FONTS_NAME_H
#define XOS_SYSTEM_FONTS_NAME_H

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace XOS::SystemFonts::Detail {

/**
 * @brief Supplies matching hash and equality operations for heterogeneous lookup.
 */
struct Name {
    /**
     * @brief Enables string_view queries against owned string keys.
     */
    using is_transparent = void;

    /**
     * @brief Folds ASCII letters while preserving multibyte UTF-8 sequences.
     * @param byte One code unit.
     * @return Lowercase ASCII or the original byte.
     */
    [[nodiscard]] static constexpr unsigned char Fold(unsigned char byte) noexcept {
        return byte >= 'A' && byte <= 'Z' ? byte + ('a' - 'A') : byte;
    }

    /**
     * @brief Computes FNV-1a directly over folded bytes.
     * @param text Borrowed name or query.
     * @return Hash consistent with case-insensitive equality.
     */
    [[nodiscard]] std::size_t operator()(std::string_view text) const noexcept {
        /*
         * Use a fixed seed on every thread so a built index never depends on locale changes.
         */
        std::uint32_t hash = 2166136261u;
        for (unsigned char byte : text) {
            hash = (hash ^ Fold(byte)) * 16777619u;
        }
        return hash;
    }

    /**
     * @brief Checks for an exact match after ASCII folding.
     * @param left First name.
     * @param right Second name.
     * @return True when every folded byte agrees.
     */
    [[nodiscard]] bool operator()(std::string_view left, std::string_view right) const noexcept {
        if (left.size() != right.size()) {
            return false;
        }

        /*
         * Stop at the first differing byte, including within a non-ASCII sequence.
         */
        for (std::size_t i = 0; i < left.size(); ++i) {
            if (Fold(left[i]) != Fold(right[i])) {
                return false;
            }
        }
        return true;
    }
};

}

#endif
