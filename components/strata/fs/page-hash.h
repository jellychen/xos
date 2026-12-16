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
 * @param initial Optional individual seeds replacing the common seed for disjoint slices.
 * @return Portable signed candidate keys in the same order.
 */
template <std::size_t Count, bool Checkpoint = false>
std::array<Number, Count> Fingerprints(
    ByteView                                bytes,
    std::uint64_t                           seed,
    const std::array<SliceRecord*, Count>&  records = {},
    const std::array<std::uint64_t, Count>* initial = nullptr) {
    STRATA_IO_STAGE(HASH);

    constexpr std::uint64_t          kMultiplier = 0x9e3779b185ebca87ULL;
    const auto                       size        = bytes.size() / Count;
    std::array<std::uint64_t, Count> hashes{};
    if (initial) {
        hashes = *initial;
    } else {
        hashes.fill(seed);
    }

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

/**
 * @brief Verify consecutive complete intervals against every saved intermediate state.
 * @tparam Count Number of independent hash chains to interleave.
 * @param bytes Exactly Count full intervals of decoded plaintext.
 * @param record Previously verified or writer-generated states of this physical payload.
 * @param first Zero-based index of the first interval in the payload.
 * @return True when every chain reaches its expected end state.
 */
template <std::size_t Count>
bool VerifyIntervals(ByteView bytes, const SliceRecord& record, std::size_t first) {
    /*
     * The last state alone cannot authenticate disjoint intervals. Each
     * starts at its own known predecessor and must match its own endpoint.
     */
    std::array<std::uint64_t, Count> seeds;
    for (std::size_t i = 0; i < Count; ++i) {
        seeds[i] = first + i ? record.states_[first + i - 1] : record.length_;
    }
    const auto hashes = Fingerprints<Count>(bytes, 0, {}, &seeds);
    for (std::size_t i = 0; i < Count; ++i) {
        if (static_cast<std::uint64_t>(hashes[i]) != record.states_[first + i]) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Verify a boundary-aligned range using the original rolling hash.
 * @param bytes Decoded covering intervals, including a possible short last interval.
 * @param record Checkpoints for the same validated payload.
 * @param first Index of the first supplied interval.
 * @return False on an invalid interval or a mismatch anywhere in the range.
 */
inline bool VerifyIntervals(ByteView bytes, const SliceRecord& record, std::size_t first) {
    constexpr auto kWidth = SliceRecord::width_;
    if (bytes.empty() || first >= record.states_.size() ||
        record.length_ > record.states_.size() * kWidth || bytes.size() > record.length_ ||
        first * kWidth > record.length_ - bytes.size()) {
        return false;
    }

    /*
     * Four independent multiplies cover a typical aligned page in four
     * steps. A two-lane pass also covers one independent compressed frame.
     */
    while (bytes.size() >= 4 * kWidth) {
        if (!VerifyIntervals<4>(bytes.first(4 * kWidth), record, first)) {
            return false;
        }
        first += 4;
        bytes = bytes.subspan(4 * kWidth);
    }
    if (bytes.size() >= 2 * kWidth) {
        if (!VerifyIntervals<2>(bytes.first(2 * kWidth), record, first)) {
            return false;
        }
        first += 2;
        bytes = bytes.subspan(2 * kWidth);
    }
    while (!bytes.empty()) {
        const auto part = bytes.first(std::min(bytes.size(), kWidth));
        const auto seed = first ? record.states_[first - 1] : record.length_;
        if (static_cast<std::uint64_t>(Fingerprints<1>(part, seed).front()) !=
            record.states_[first]) {
            return false;
        }
        ++first;
        bytes = bytes.subspan(part.size());
    }
    return true;
}

}

#endif
