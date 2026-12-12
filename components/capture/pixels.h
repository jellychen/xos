/**
 * @file pixels.h
 * @brief Describes platform pixel formats without exposing FFmpeg types to native headers.
 */

#ifndef NXR_COMPONENTS_CAPTURE_DETAIL_PIXELS_H
#define NXR_COMPONENTS_CAPTURE_DETAIL_PIXELS_H

#include "backend.h"

#include <array>
#include <bit>
#include <cstring>

namespace XOS::Capture::Detail {

enum class PixelFormat { BGRA, RGBA, NV12, NV21, I420 };

/** Copy unaligned BGRA or BGRX pixels and force opaque alpha in the same pass. */
inline void CopyOpaqueBgra(std::uint8_t* dest, const std::uint8_t* src, std::size_t pixels) {
    constexpr auto alpha = std::endian::native == std::endian::little ? 0xff000000u : 0xffu;
    for (std::size_t i = 0; i < pixels; ++i) {
        std::uint32_t value;
        std::memcpy(&value, src + i * 4, sizeof(value));
        value |= alpha;
        std::memcpy(dest + i * 4, &value, sizeof(value));
    }
}

/** Fill an allocated BGRA frame from validated native planes. */
[[nodiscard]] bool ConvertPixels(VideoFrame& frame, PixelFormat format,
    const std::array<const std::uint8_t*, 4>& planes, const std::array<int, 4>& strides,
    bool fullRange = false, int uStep = 1, int vStep = 1);

}  // namespace XOS::Capture::Detail

#endif  // NXR_COMPONENTS_CAPTURE_DETAIL_PIXELS_H
