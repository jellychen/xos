/**
 * @file gaussian-depth-order.cc
 * @brief Sort large Gaussian streams with stable radix passes and reusable work storage.
 */

#include "gaussian-depth-order.h"
#include "../core/parallel-work.h"

#include <algorithm>
#include <array>
#include <utility>

namespace XOS::Nerion::Detail {

/**
 * @brief Reorder visible indices while preserving input order for equal depths.
 * @param keys Packed visible keys in original source order.
 * @return Borrowed view of the sorted input or retained scratch storage.
 */
std::span<const std::uint64_t> GaussianDepthOrder::Sort(std::span<std::uint64_t> keys) {
    // Small visible ranges fit in cache and avoid allocating or scheduling radix work.
    constexpr std::size_t kRadixThreshold = 32768;
    if (keys.size() < kRadixThreshold) {
        std::ranges::sort(keys);
        return keys;
    }

    // Keep histograms private to 8 KiB per block. Three passes cover all 32 depth bits.
    constexpr unsigned    kDigitBits = 11;
    constexpr std::size_t kBins      = 1u << kDigitBits;
    constexpr std::size_t kBlock     = 16384;
    const auto            blocks     = (keys.size() + kBlock - 1) / kBlock;
    scratch_.resize(keys.size());
    offsets_.resize(blocks * kBins);
    auto source      = keys;
    auto destination = std::span{scratch_};

    // Less significant digits go first. Each pass preserves source order within a bin.
    for (unsigned shift = 0; shift < 32; shift += kDigitBits) {
        const auto bins  = std::size_t{1} << std::min(kDigitBits, 32 - shift);
        const auto digit = [=](std::uint64_t key) { return key >> (32 + shift) & (bins - 1); };
        std::array<std::uint32_t, kBins> positions{};

        ParallelFor(std::size_t{0}, blocks, [&](std::size_t block) {
            const auto  first  = block * kBlock;
            const auto  end    = std::min(first + kBlock, keys.size());
            auto* const counts = offsets_.data() + block * kBins;
            std::fill_n(counts, bins, 0u);
            for (auto i = first; i < end; ++i) {
                ++counts[digit(source[i])];
            }
        });

        // Sum each block contiguously. Converting counts to offsets in block order gives
        // each worker a disjoint output interval within every bin, without atomics.
        for (std::size_t block = 0; block < blocks; ++block) {
            const auto* counts = offsets_.data() + block * kBins;
            for (std::size_t bin = 0; bin < bins; ++bin) {
                positions[bin] += counts[bin];
            }
        }
        std::uint32_t begin     = 0;
        bool          identical = false;
        for (std::size_t bin = 0; bin < bins; ++bin) {
            const auto count = std::exchange(positions[bin], begin);
            begin += count;
            identical |= count == keys.size();
        }
        // A uniform digit cannot change the order and needs no scatter or buffer swap.
        if (identical) {
            continue;
        }
        for (std::size_t block = 0; block < blocks; ++block) {
            auto* const offsets = offsets_.data() + block * kBins;
            for (std::size_t bin = 0; bin < bins; ++bin) {
                const auto count = std::exchange(offsets[bin], positions[bin]);
                positions[bin] += count;
            }
        }

        ParallelFor(std::size_t{0}, blocks, [&](std::size_t block) {
            const auto  first   = block * kBlock;
            const auto  end     = std::min(first + kBlock, keys.size());
            auto* const offsets = offsets_.data() + block * kBins;
            for (auto i = first; i < end; ++i) {
                const auto key                     = source[i];
                destination[offsets[digit(key)]++] = key;
            }
        });
        std::swap(source, destination);
    }
    return source;
}

}  // namespace XOS::Nerion::Detail
