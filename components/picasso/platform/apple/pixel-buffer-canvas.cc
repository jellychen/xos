/**
 * @file pixel-buffer-canvas.cc
 * @brief Direct CPU-write mappings for Core Video buffers on macOS and iOS.
 */

#include "../platform.h"
#include "../../core/failure.h"

#include <CoreVideo/CVPixelBuffer.h>
#include <bit>
#include <limits>
#include <stdexcept>
#include <utility>

namespace XOS::Picasso {

/**
 * @brief Retains and locks the supplied surface until the returned canvas is destroyed.
 * @param buffer CPU-accessible packed premultiplied BGRA pixel buffer.
 * @return A directly mapped canvas preserving the native stride and row padding.
 */
Canvas Platform::CreateCanvas(CVPixelBufferRef buffer) {
    if (buffer == nullptr || CVPixelBufferIsPlanar(buffer) ||
        CVPixelBufferGetPixelFormatType(buffer) != kCVPixelFormatType_32BGRA ||
        std::endian::native != std::endian::little) {
        Detail::Fail<std::invalid_argument>("Picasso requires a packed BGRA pixel buffer");
    }
    if (CVPixelBufferLockBaseAddress(buffer, 0) != kCVReturnSuccess) {
        Detail::Fail<std::runtime_error>("Picasso could not map the pixel buffer for writing");
    }
    std::shared_ptr<void> mapping(CVPixelBufferRetain(buffer), [](void* retained) {
        auto pixels = static_cast<CVPixelBufferRef>(retained);
        CVPixelBufferUnlockBaseAddress(pixels, 0);
        CVPixelBufferRelease(pixels);
    });

    const auto width  = CVPixelBufferGetWidth(buffer);
    const auto height = CVPixelBufferGetHeight(buffer);
    const auto bytes  = CVPixelBufferGetBytesPerRow(buffer);
    auto*      base   = static_cast<std::uint32_t*>(CVPixelBufferGetBaseAddress(buffer));
    if (!std::in_range<int>(width) || !std::in_range<int>(height) || !width || !height || !base ||
        reinterpret_cast<std::uintptr_t>(base) % alignof(std::uint32_t) || bytes % sizeof(*base) ||
        bytes / sizeof(*base) < width ||
        bytes > static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max()) / height) {
        Detail::Fail<std::invalid_argument>("Picasso pixel buffer layout is not representable");
    }
    const auto stride = bytes / sizeof(*base);
    Canvas     canvas(
        std::unique_ptr<Image>(new Image(
            static_cast<int>(width), static_cast<int>(height), {base, stride * height}, stride)),
        std::nullopt,
        nullptr);
    canvas.mapping_ = std::move(mapping);
    return canvas;
}

}
