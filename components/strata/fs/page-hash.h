/**
 * @file page-hash.h
 * @brief Format-stable single and interleaved page fingerprints.
 */

#ifndef STRATA_FS_PAGE_HASH_H
#define STRATA_FS_PAGE_HASH_H

#include "io-cost.h"
#include "slice-record.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

namespace XOS::Strata::Detail {

/**
 * @brief Compute independent persisted fingerprints in one pass with no format change.
 * @tparam Count Number of equally sized adjacent pages, one for ordinary lookups.
 * @tparam Checkpoint Save states after each 4 KiB interval and the final short suffix.
 * @param bytes Concatenated input pages in logical order.
 * @param seed Initial state, normally the page length or a verified preceding slice state.
 * @param records Unpublished checkpoint records, required only in checkpoint mode.
 * @return Portable signed candidate keys in the same order.
 */
template <std::size_t Count, bool Checkpoint = false>
std::array<Number, Count> Fingerprints(
    ByteView                               bytes,
    std::uint64_t                          seed,
    const std::array<SliceRecord*, Count>& records = {}) {
    STRATA_IO_STAGE(HASH);

    constexpr std::uint64_t          kMultiplier = 0x9e3779b185ebca87ULL;
    const auto                       size        = bytes.size() / Count;
    std::array<std::uint64_t, Count> hashes{};
    hashes.fill(seed);

    /*
     * Each hash depends on its own previous word. Interleaving independent
     * chains hides multiply latency without reordering any single page.
     */
    std::size_t pos  = 0;
    const auto  step = Checkpoint ? SliceRecord::width_ : size;
    for (std::size_t begin = 0; begin < size; begin += step) {
        const auto end = std::min(begin + step, size);
        for (; pos + 8 <= end; pos += 8) {
            for (std::size_t i = 0; i < Count; ++i) {
                const auto*   data = bytes.data() + i * size + pos;
                std::uint64_t word = 0;
                std::memcpy(&word, data, 8);
                if constexpr (std::endian::native == std::endian::big) {
                    word = 0;
                    for (int j = 7; j >= 0; --j) {
                        word = (word << 8) | data[j];
                    }
                }
                hashes[i] = std::rotl(hashes[i] ^ (word * kMultiplier), 27) * kMultiplier;
            }
        }
        if constexpr (Checkpoint) {
            if (end % SliceRecord::width_ == 0) {
                for (std::size_t i = 0; i < Count; ++i) {
                    records[i]->states_[end / SliceRecord::width_ - 1] = hashes[i];
                }
            }
        } else {
            break;
        }
    }
    for (; pos < size; ++pos) {
        for (std::size_t i = 0; i < Count; ++i) {
            hashes[i] = (hashes[i] ^ bytes[i * size + pos]) * kMultiplier;
        }
    }
    if constexpr (Checkpoint) {
        if (size % SliceRecord::width_) {
            for (std::size_t i = 0; i < Count; ++i) {
                records[i]->states_[size / SliceRecord::width_] = hashes[i];
            }
        }
    }
    return std::bit_cast<std::array<Number, Count>>(hashes);
}

}

#endif
