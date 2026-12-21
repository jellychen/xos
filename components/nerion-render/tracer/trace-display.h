/**
 * @file trace-display.h
 * @brief Quantize tone-mapped trace channels for display.
 */

#ifndef NXR_RENDER_TRACER_TRACE_DISPLAY_H
#define NXR_RENDER_TRACER_TRACE_DISPLAY_H

#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Encode a display-linear channel as the nearest sRGB byte.
 * @param linear Finite tone-mapped channel in [0, 1].
 * @return Rounded sRGB value in [0, 255].
 */
[[nodiscard]] std::uint8_t EncodeTraceSrgb(float linear) noexcept;

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_DISPLAY_H
