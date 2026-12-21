/**
 * @file half-radiance.h
 * @brief Common binary16 truncation for radiance loaders and raster targets.
 */

#ifndef NXR_RENDER_CORE_HALF_RADIANCE_H
#define NXR_RENDER_CORE_HALF_RADIANCE_H

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Snap a nonnegative HDR sample to binary16 with rounding toward zero.
 * @param radiance Finite linear radiance before quantization.
 * @return Exact float expansion of the truncated, range-limited binary16 value.
 */
[[nodiscard]] inline float TruncateHalfRadiance(float radiance) noexcept {
    constexpr float kMinNormal = 0x1p-14f;
    constexpr float kQuantum   = 0x1p-24f;
    constexpr float kMaxValue  = 65504.0f;
    // Half subnormals share one absolute step. Normal values discard 13 mantissa bits.
    if (radiance < kMinNormal) {
        return std::floor(radiance / kQuantum) * kQuantum;
    }
    const auto bits = std::bit_cast<std::uint32_t>(std::min(radiance, kMaxValue));
    return std::bit_cast<float>(bits & ~std::uint32_t{0x1fff});
}

}  // namespace XOS::Nerion::Detail
#endif
