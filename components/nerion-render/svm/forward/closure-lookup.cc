/**
 * @file closure-lookup.cc
 * @brief Pack independent reflection integrals and film-space thresholds.
 */

#include "closure-lookup.h"

#include <glm/gtc/packing.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Retain a single atlas for all draws without adding a sampler to a pipeline.
 * @return Immutable linear texture in bottom-up screen sampling order.
 */
const std::shared_ptr<const Texture>& ClosureLookup() {
    /*
     * Christoph Peters, Free Blue Noise Textures (CC0), 64_64/LDR_RGBA_0.png.
     * https://github.com/Calinou/free-blue-noise-textures/blob/master/64_64/LDR_RGBA_0.png
     * Source SHA-256 6178e0d3c899ddf38e116daff43eb5f60cff008131c7b66d62907e11d7e31f0f.
     * Rank(x,y) is the red byte at source coordinate (y,x). Integer reads
     * fetch alpha directly. Only the GGX coefficients use linear filtering.
     */
    static const auto tile = [] {
        static constexpr std::array<std::uint8_t, 4096> ranks{
#include "closure-noise.inc"
        };
        static constexpr std::array<std::uint16_t, 3 * 4096> integrals{
#include "closure-ggx.inc"
        };
        /*
         * The 16 slices use RGB for the inner interface and alpha for the
         * exterior transmission basis. Keep the rank page at its original
         * texel coordinates for integer fetches on every adapter.
         */
        static constexpr std::array<std::uint64_t, 16 * 4096> glass{
#include "glass-grid.inc"
        };
        static_assert(
            ranks.size() + glass.size() == kClosureLookupSize.width_ * kClosureLookupSize.height_);
        std::vector<std::uint16_t> data(4 * (ranks.size() + glass.size()));
        for (std::size_t i = 0; i < ranks.size(); ++i) {
            std::copy_n(integrals.data() + i * 3, 3, data.data() + i * 4);
            data[i * 4 + 3] = glm::packHalf1x16(ranks[i] / 256.f);
        }
        /*
         * Little-endian hosts can directly copy the prepacked RGBA words.
         * Elsewhere unpack the four channels in logical component order.
         */
        auto* first = data.data() + ranks.size() * 4;
        if constexpr (std::endian::native == std::endian::little) {
            std::memcpy(first, glass.data(), sizeof(glass));
        } else {
            for (const auto texel : glass) {
                for (unsigned shift = 0; shift < 64; shift += 16) {
                    *first++ = static_cast<std::uint16_t>(texel >> shift);
                }
            }
        }
        return Texture::FromRgba16f(kClosureLookupSize, std::move(data));
    }();
    return tile;
}

}  // namespace XOS::Nerion::Detail
