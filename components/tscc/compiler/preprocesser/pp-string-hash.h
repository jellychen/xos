/**
 * @file pp-string-hash.h
 * @brief Hashes string views for use in standard unordered containers.
 */

#ifndef TSCC_PP_STRING_HASH_H
#define TSCC_PP_STRING_HASH_H

#include <string_view>

namespace XOS::TSCC::PP {

/**
 * @brief Hashes string bytes for use in standard unordered containers.
 */
struct TStringHash {
    /**
     * @brief Computes a 32-bit FNV-1a hash from the borrowed bytes.
     *
     * @param s Spelling to hash.
     * @return Hash value derived from the string bytes.
     */
    std::size_t operator()(std::string_view s) const noexcept {
        unsigned hash = 2166136261U;
        for (const unsigned char byte : s) {
            hash ^= byte;
            hash *= 16777619U;
        }
        return hash;
    }
};

}  // namespace XOS::TSCC::PP

#endif
