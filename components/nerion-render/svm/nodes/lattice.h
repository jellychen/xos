/**
 * @file lattice.h
 * @brief Share deterministic coordinate hashing between procedural fields.
 */

#ifndef NXR_RENDER_BACKEND_NATIVE_LATTICE_H
#define NXR_RENDER_BACKEND_NATIVE_LATTICE_H

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Map one to four coordinates to a repeatable lattice sample using Jenkins lookup3.
 * @tparam N Texture key length in words.
 * @param key Signed lattice indices or IEEE-754 component bits, read modulo 2^32.
 * @return Unsigned sample for gradient selection or conversion to a unit interval.
 */
template <std::size_t N>
constexpr std::uint32_t Lattice(std::array<std::uint32_t, N> key) noexcept {
    static_assert(N >= 1 && N <= 4);
    constexpr std::uint32_t      kSeed = 0xdeadbeefu + 13u + 4u * N;
    std::array<std::uint32_t, 3> lanes{kSeed + key[0], kSeed + (N > 1 ? key[1] : 0u), kSeed};
    if constexpr (N >= 3) {
        lanes[2] += key[2];
    }

    /*
     * The fourth word belongs to a second block. Cycle the three unsigned
     * accumulators so that overflow is defined even for negative grid locations.
     */
    if constexpr (N == 4) {
        unsigned i = 0;
        for (const int angle : {4, 6, 8, 16, 19, 4}) {
            auto& prior = lanes[(i + 2) % 3];
            lanes[i]    = (lanes[i] - prior) ^ std::rotl(prior, angle);
            i           = (i + 1) % 3;
            prior += lanes[i];
        }
        lanes[0] += key[3];
    }
    unsigned i = 2;
    for (const int angle : {14, 11, 25, 16, 4, 14, 24}) {
        const auto prior = lanes[(i + 2) % 3];
        lanes[i]         = (lanes[i] ^ prior) - std::rotl(prior, angle);
        i                = (i + 1) % 3;
    }
    return lanes[2];
}

/**
 * @brief Preserve the exact component representation for point sampling.
 * @param value A single texture coordinate.
 * @return The binary32 word without numeric conversion.
 */
constexpr std::uint32_t Bits(float value) noexcept {
    return std::bit_cast<std::uint32_t>(value);
}

}  // namespace XOS::Nerion::Detail

#endif
