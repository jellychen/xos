/**
 * @file trace-film.cc
 * @brief Generate camera strata with the stochastic Sobol construction by Helmer et al.
 */

#include "trace-film.h"

#include <algorithm>
#include <array>
#include <bit>
#include <mutex>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Derive the previous stratum for each newly populated half of the sequence.
 * @param degree Degree of the Sobol polynomial for the second or third coordinate.
 * @return XOR masks in increasing order of dyadic subdivision.
 */
consteval auto ParentMasks(unsigned degree) noexcept {
    /*
     * Columns store the leading fractional bit in the least significant position.
     * Remove the new diagonal bit and solve the triangular system over GF(2).
     */
    std::array<unsigned, 13> columns{1, 3};
    std::array<unsigned, 13> parents{};
    for (unsigned i = 1; i < columns.size(); ++i) {
        if (i >= degree) {
            const auto first = columns[i - degree];
            columns[i]       = (first << degree) ^ first;
            if (degree == 2) {
                columns[i] ^= columns[i - 1];
            }
        }
        unsigned prefix = columns[i] ^ (1u << i);
        while (prefix) {
            const auto j = std::bit_width(prefix) - 1u;
            parents[i] |= 1u << j;
            prefix ^= columns[j];
        }
    }
    return parents;
}

/**
 * @brief Mix a point counter using the two-multiply Hash Prospector permutation.
 * @param counter Independent coordinate index.
 * @return Permuted bits with a nonzero image for zero.
 */
constexpr std::uint32_t MixCounter(std::uint32_t counter) noexcept {
    const auto first  = (counter ^ (counter >> 16)) * 0x21f0aaadu;
    const auto second = (first ^ (first >> 15)) * 0xd35a2d97u;
    return second ^ (second >> 15) ^ 0xe6fe3bebu;
}

/**
 * @brief Integrate a unit box over the 1024 filter entries used for film reconstruction.
 * @param coordinate Uniform position in the unit interval.
 * @return Offset from the lower film edge.
 */
float BoxFilter(float coordinate) noexcept {
    /*
     * The symmetric inverse CDF spans entries 0 through 1022. Interpolation
     * between the right endpoint and the spare zero entry wraps back to zero.
     */
    const float position = coordinate * 1023.f;
    return std::min(position / 1022.f, 1023.f - position);
}

/**
 * @brief Build only the film and optional pupil planes needed by a frame.
 * @param stride Power of two in the range 256 through 8192.
 * @param aperture Include the second and third dimensions for the lens.
 * @return Immutable storage with a 16-byte device header followed by point pairs.
 * @throws std::bad_alloc If the requested storage cannot be allocated.
 */
std::shared_ptr<const std::vector<glm::vec2>> Generate(unsigned stride, bool aperture) {
    constexpr auto second = ParentMasks(1);
    constexpr auto third  = ParentMasks(2);
    const auto     count  = stride * 256u;
    auto           data =
        std::make_shared<std::vector<glm::vec2>>(2u + count * (aperture ? 2u : 1u), glm::vec2{0});
    data->front().x = float(stride);

    for (unsigned pattern = 0; pattern < 256; ++pattern) {
        constexpr unsigned salt    = 0x44605a73u;
        const auto         start   = MixCounter(pattern ^ salt ^ (salt << 19));
        const auto         uniform = [start](unsigned i) {
            return float(MixCounter(start + i)) * (1.f / 4294967808.f);
        };
        auto* pixel = data->data() + 2 + pattern * stride;
        auto* lens  = aperture ? pixel + count : nullptr;
        pixel[0]    = {uniform(0), uniform(1)};
        if (lens) {
            lens[0] = {pixel[0].y, uniform(2)};
        }

        /*
         * Fill the complementary half of each occupied stratum. Keep a four-word
         * counter spacing so enabling the lens leaves the film sequence unchanged.
         */
        for (unsigned level = 0, half = 1; half < stride; ++level, half *= 2) {
            const auto split = [scale = float(half * 2)](float prior, float jitter) {
                return (float(unsigned(prior * scale) ^ 1u) + jitter) / scale;
            };
            for (unsigned i = 0; i < half; ++i) {
                const auto n = half + i;
                pixel[n]     = {
                    split(pixel[i].x, uniform(4 * n)),
                    split(pixel[i ^ second[level]].y, uniform(4 * n + 1))};
                if (lens) {
                    lens[n] = {pixel[n].y, split(lens[i ^ third[level]].y, uniform(4 * n + 2))};
                }
            }
        }

        /*
         * Filter only after the last subdivision. The aperture uses the original
         * uniform samples. Neither device nor CPU needs a filter lookup per ray.
         */
        for (auto& point : std::span{pixel, stride}) {
            point = {BoxFilter(point.x), BoxFilter(point.y)};
        }
    }
    return data;
}

}  // namespace

/**
 * @brief Select a reusable pattern size once per job before starting worker tiles.
 * @param samples Total sample budget, or zero when using procedural sampling.
 * @param aperture Generate a separate uniform plane when the lens has finite area.
 * @throws std::bad_alloc If allocating a new sequence bank fails.
 */
void TraceFilm::Prepare(unsigned samples, bool aperture) {
    if (!samples || (samples == 1 && !aperture)) {
        *this   = {};
        stride_ = samples;
        return;
    }

    /*
     * Retain only the most recent size for each lens mode. In-flight frames
     * keep their own shared reference when later renders replace a cache entry.
     */
    static std::mutex     locks[2];
    static TraceFilm      cache[2];
    const auto            stride = std::bit_ceil(std::clamp(samples, 256u, 8192u));
    const std::lock_guard lock{locks[aperture]};
    auto&                 entry = cache[aperture];
    if (entry.stride_ != stride) {
        entry.points_ = Generate(stride, aperture);
        entry.stride_ = stride;
    }
    *this = entry;
}

/**
 * @brief Select a Sobol pattern and permutation with a full-frame coordinate hash.
 * @param x Horizontal coordinate starting at zero.
 * @param y Vertical coordinate starting at the bottom.
 * @param seed Job seed.
 * @param dimension Zero for film and one for lens.
 * @return Pattern offset in pairs and a Wang shuffle seed.
 */
glm::uvec2 TraceFilm::Sequence(unsigned x, unsigned y, unsigned seed, unsigned dimension)
    const noexcept {
    constexpr auto kMultiplier = 1103515245u;
    const auto     a           = kMultiplier * (y ^ (x >> 1));
    const auto     b           = kMultiplier * (x ^ (y >> 1));
    const auto     key         = seed ^ (kMultiplier * (a ^ (b >> 3)));

    /*
     * Specialize the index permutation to 256 patterns. Only the low byte
     * is live after each multiplication, so no rejection loop is needed.
     */
    auto p          = (((dimension ^ key) * 61u) ^ (key >> 16)) & 255u;
    p               = (((p ^ (p >> 4) ^ (key >> 8)) * 63u) ^ (key >> 23)) & 255u;
    p               = ((p ^ (p >> 1)) * ((key >> 27) | 1u) * 59u) & 255u;
    p               = ((p ^ (p >> 2)) * 195u) & 255u;
    p               = ((p ^ (p >> 2)) * 223u) & 255u;
    const auto wang = (key ^ 61u ^ dimension) * 9u;
    return {(p ^ (p >> 5)) * stride_, (wang ^ (wang >> 4)) * 0x27d4eb2du};
}

}  // namespace XOS::Nerion::Detail
