/**
 * @file pixels.h
 * @brief Describes platform pixel formats without exposing FFmpeg types to native headers.
 */

#ifndef NXR_COMPONENTS_CAPTURE_DETAIL_PIXELS_H
#define NXR_COMPONENTS_CAPTURE_DETAIL_PIXELS_H

#include "backend.h"

#include <array>

namespace XOS::Capture::Detail {

enum class PixelFormat { BGRA, RGBA, NV12, NV21, I420 };

/** Fill an allocated BGRA frame from validated native planes. */
[[nodiscard]] bool ConvertPixels(VideoFrame& frame, PixelFormat format,
    const std::array<const std::uint8_t*, 4>& planes, const std::array<int, 4>& strides,
    bool fullRange = false);

}  // namespace XOS::Capture::Detail

#endif  // NXR_COMPONENTS_CAPTURE_DETAIL_PIXELS_H
