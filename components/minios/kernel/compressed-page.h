/**
 * @file compressed-page.h
 * @brief Lossless half-frame encoding for sparse or mostly uniform pages.
 */

#ifndef MINIOS_KERNEL_COMPRESSED_PAGE_H
#define MINIOS_KERNEL_COMPRESSED_PAGE_H

#include "kernel/page-pool.h"

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief A majority word, one exception bit per word and the exceptions in order.
 * @details Any page fitting in half a frame has a strict majority in this format.
 * No allocation or pointer into the original page survives compression.
 */
class CompressedPage {
    /**
     * @brief Number of 64-bit words per uncompressed page.
     */
    static constexpr size_t kWords = kPageSize / sizeof(uint64_t);

    /**
     * @brief Number of bitmap words covering all source positions.
     */
    static constexpr size_t kMasks = kWords / 64;

    /**
     * @brief Maximum exceptions that fit in the compressed slot.
     */
    static constexpr size_t kLimit = kWords / 2 - kMasks - 1;
    static_assert(kWords % 64 == 0);

public:

    /**
     * @brief Returns the encoded prefix length in bytes, or zero if the page does not fit.
     */
    [[nodiscard]] size_t Encode(const uint64_t* source) noexcept {
        /*
         * The middle word is usually the fill value on sparse anonymous pages.
         * Fall back to the exact majority if the sample was an exception.
         */
        const uint64_t candidate = source[kWords / 2];
        fill_                    = candidate;
        if (const size_t bytes = EncodeWords(source)) {
            return bytes;
        }
        unsigned votes = 0;
        for (size_t i = 0; i < kWords; ++i) {
            if (!votes) {
                fill_ = source[i];
            }
            if (source[i] == fill_) {
                ++votes;
            } else {
                --votes;
            }
        }
        return fill_ != candidate ? EncodeWords(source) : 0;
    }

    /**
     * @brief Computes the live prefix before expanding over the source frame.
     * @return Encoded byte count, including the fill word and position masks.
     */
    [[nodiscard]] size_t EncodedSize() const noexcept {
        size_t words = 1 + kMasks;
        for (uint64_t bits : masks_) {
            while (bits) {
                bits &= bits - 1;
                ++words;
            }
        }
        return words * sizeof(uint64_t);
    }

    /**
     * @brief Restores all words into a non-overlapping destination frame.
     */
    void Decode(uint64_t* target) const noexcept {
        if (fill_ == 0) {
            __builtin_memset(target, 0, kPageSize);
        } else {
            for (size_t i = 0; i < kWords; ++i) {
                target[i] = fill_;
            }
        }
        size_t count = 0;
        for (size_t group = 0; group < kMasks; ++group) {
            for (uint64_t mask = masks_[group]; mask; mask &= mask - 1) {
                target[group * 64 + __builtin_ctzll(mask)] = values_[count++];
            }
        }
    }

private:

    /**
     * @brief Writes exceptions for the current candidate, stopping at capacity.
     */
    [[nodiscard]] size_t EncodeWords(const uint64_t* source) noexcept {
        size_t count = 0;
        for (size_t group = 0; group < kMasks; ++group) {
            uint64_t mask = 0;
            for (unsigned bit = 0; bit < 64; bit += 8) {
                const uint64_t* block = source + group * 64 + bit;

                /*
                 * Skip a uniform cache line without eight branches or mask updates.
                 */
                uint64_t changed = 0;
                for (unsigned i = 0; i < 8; ++i) {
                    changed |= block[i] ^ fill_;
                }
                if (!changed) {
                    continue;
                }
                for (unsigned i = 0; i < 8; ++i) {
                    if (block[i] == fill_) {
                        continue;
                    }
                    if (count == kLimit) {
                        return 0;
                    }
                    mask |= uint64_t{1} << (bit + i);
                    values_[count++] = block[i];
                }
            }
            masks_[group] = mask;
        }
        return (1 + kMasks + count) * sizeof(uint64_t);
    }

    /**
     * @brief Repeated word used for positions absent from the bitmap.
     */
    uint64_t fill_;

    /**
     * @brief Set bits identify positions with explicit values.
     */
    uint64_t masks_[kMasks];

    /**
     * @brief Exceptional words in increasing source position order.
     */
    uint64_t values_[kLimit];
};

static_assert(sizeof(CompressedPage) * 2 == kPageSize);

}  // namespace XOS::MiniOS::Detail

#endif
