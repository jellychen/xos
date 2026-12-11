/**
 * @file blend-color.h
 * @brief Color blending in the source-over overlap.
 */

#ifndef XOS_PICASSO_CORE_BLEND_COLOR_H
#define XOS_PICASSO_CORE_BLEND_COLOR_H

#include "blend-operator.h"

#include <cstdint>

namespace XOS::Picasso::Detail {

/**
 * @brief Identifies artistic modes computed before quantization to native ARGB.
 * @param operation Selected compositing operation.
 * @return Whether source mask alpha must retain its fractional precision.
 */
[[nodiscard]] constexpr bool UsesWideBlend(BlendOperator operation) noexcept {
    return operation == BlendOperator::COLOR_DODGE || operation == BlendOperator::COLOR_BURN ||
           operation == BlendOperator::SOFT_LIGHT || operation >= BlendOperator::HSL_HUE;
}

/**
 * @brief Composites a pixel using a separable or nonseparable blend mode.
 * @param source Source pixel in premultiplied ARGB.
 * @param destination Backdrop in premultiplied ARGB.
 * @param operation Blend mode ranging from multiply to HSL luminosity.
 * @param mask Source alpha multiplier for wide color modes.
 * @return Premultiplied ARGB result.
 */
[[nodiscard]] std::uint32_t BlendColor(
    std::uint32_t source,
    std::uint32_t destination,
    BlendOperator operation,
    unsigned      mask = 255) noexcept;

}

#endif
