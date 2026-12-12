/**
 * @file pixel-buffer.cc
 * @brief Validates external buffers and converts between native and explicit pixel layouts.
 */

#include "pixel-buffer.h"
#include "../opt/rgb565.h"
#include "../core/failure.h"

#include "image.h"
#include "pixel-export.h"
#include "pixel-import.h"
#include "../core/composite.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <functional>
#include <limits>
#include <stdexcept>

namespace XOS::Picasso {

namespace {

/**
 * @brief Identifies layouts that can be transferred without converting individual pixels.
 * @param format External representation supplied by a display or memory buffer.
 * @return True for native ARGB words and byte-identical little-endian BGRA storage.
 */
constexpr bool IsNativeFormat(PixelFormat format) noexcept {
    return format == PixelFormat::ARGB32_PREMULTIPLIED ||
           (std::endian::native == std::endian::little &&
            format == PixelFormat::BGRA8888_PREMULTIPLIED);
}

/**
 * @brief Finds the storage width of a supported external pixel.
 * @param format Encoding of the buffer.
 * @return Bytes per pixel.
 * @throws std::invalid_argument If the encoding is unknown.
 */
std::size_t PixelWidth(PixelFormat format) {
    switch (format) {
    case PixelFormat::ARGB32_PREMULTIPLIED:
    case PixelFormat::BGRA8888_PREMULTIPLIED:
    case PixelFormat::RGBA8888_PREMULTIPLIED:
    case PixelFormat::RGBA8888:
    case PixelFormat::RGBX8888:               return 4;
    case PixelFormat::RGB888:                 return 3;
    case PixelFormat::RGB565:                 return 2;
    case PixelFormat::A8:                     return 1;
    }
    Detail::Fail<std::invalid_argument>("Picasso pixel format is unsupported");
}

/**
 * @brief Validates the byte layout before any buffer address is computed.
 * @param buffer External writable buffer.
 * @param bytesPerPixel Storage width of its pixel format.
 * @return Effective row stride, including any padding.
 */
std::size_t ValidateBuffer(PixelBuffer buffer, std::size_t bytesPerPixel) {
    if (buffer.width_ < 0 || buffer.height_ < 0) {
        Detail::Fail<std::invalid_argument>("Picasso pixel buffer dimensions are negative");
    }
    const auto width  = static_cast<std::size_t>(buffer.width_);
    const auto height = static_cast<std::size_t>(buffer.height_);
    if (height == 0 || width == 0) {
        return 0;
    }
    if (width > std::numeric_limits<std::size_t>::max() / bytesPerPixel) {
        Detail::Fail<std::invalid_argument>("Picasso pixel buffer row overflows");
    }
    const auto row    = width * bytesPerPixel;
    const auto stride = buffer.stride_ == 0 ? row : buffer.stride_;
    if (stride < row || row > buffer.bytes_.size() ||
        height - 1 > (buffer.bytes_.size() - row) / stride) {
        Detail::Fail<std::invalid_argument>("Picasso pixel buffer extent exceeds its storage");
    }
    return stride;
}

/**
 * @brief Packs three red, green, and blue bytes.
 * @param red Red byte.
 * @param green Green byte.
 * @param blue Blue byte.
 * @return Low 24 bits of a native ARGB word.
 */
std::uint32_t PackRgb(unsigned red, unsigned green, unsigned blue) noexcept {
    return (red << 16) | (green << 8) | blue;
}

/**
 * @brief Reads one possibly unaligned pixel as native premultiplied ARGB.
 * @param source Pixel bytes.
 * @param format External byte layout.
 * @return Native pixel.
 */
std::uint32_t DecodePixel(const std::uint8_t* source, PixelFormat format) noexcept {
    switch (format) {
    case PixelFormat::ARGB32_PREMULTIPLIED: {
        std::uint32_t pixel;
        std::memcpy(&pixel, source, sizeof(pixel));
        return pixel;
    }
    case PixelFormat::BGRA8888_PREMULTIPLIED:
        return (std::uint32_t(source[3]) << 24) | PackRgb(source[2], source[1], source[0]);
    case PixelFormat::RGBA8888_PREMULTIPLIED:
        return (std::uint32_t(source[3]) << 24) | PackRgb(source[0], source[1], source[2]);
    case PixelFormat::RGBA8888: {
        const auto alpha = static_cast<std::uint32_t>(source[3]);
        return (alpha << 24) | Detail::ScalePixel(PackRgb(source[0], source[1], source[2]), alpha);
    }
    case PixelFormat::RGBX8888:
    case PixelFormat::RGB888:   return 0xff000000u | PackRgb(source[0], source[1], source[2]);
    case PixelFormat::RGB565:   {
        std::uint16_t pixel;
        std::memcpy(&pixel, source, sizeof(pixel));
        const unsigned red   = ((pixel >> 11) & 31u) * 255;
        const unsigned green = ((pixel >> 5) & 63u) * 255;
        const unsigned blue  = (pixel & 31u) * 255;
        return 0xff000000u | PackRgb((red + 15u) / 31u, (green + 31u) / 63u, (blue + 15u) / 31u);
    }
    case PixelFormat::A8: return std::uint32_t(source[0]) << 24;
    }
    return 0;
}

}

/**
 * @brief Resolves the validated byte stride of this buffer's external layout.
 * @return Effective distance in bytes between row starts.
 */
std::size_t PixelBuffer::RowBytes() const {
    return ValidateBuffer(*this, PixelWidth(format_));
}

/**
 * @brief Creates an owned native image from a borrowed possibly padded buffer.
 * @param buffer Source pixel storage and layout.
 * @return Newly allocated image.
 */
std::unique_ptr<Image> Image::FromPixels(PixelBuffer buffer) {
    const auto size   = PixelWidth(buffer.format_);
    const auto stride = ValidateBuffer(buffer, size);
    auto       image  = std::make_unique<Image>(buffer.width_, buffer.height_);
    const auto pixels = image->Pixels();
    if (pixels.empty()) {
        return image;
    }

    /*
     * An owned image is tightly packed. Read the whole frame in one pass only
     * when the source has the same layout, otherwise skip row padding below.
     */
    const bool native = IsNativeFormat(buffer.format_);
    if (native && stride == image->RowBytes()) {
        std::memcpy(pixels.data(), buffer.bytes_.data(), pixels.size_bytes());
        return image;
    }
    const auto width = static_cast<std::size_t>(buffer.width_);
    for (int y = 0; y < buffer.height_; ++y) {
        const auto* row    = buffer.bytes_.data() + static_cast<std::size_t>(y) * stride;
        auto        output = pixels.subspan(static_cast<std::size_t>(y) * width, width);
        if (buffer.format_ == PixelFormat::RGBA8888) {
            Detail::ImportRgba({row, width * 4}, output);
        } else if (buffer.format_ == PixelFormat::RGB565) {
            Detail::Import565({row, width * 2}, output);
        } else if (native) {
            std::memcpy(output.data(), row, width * sizeof(std::uint32_t));
        } else {
            for (std::size_t x = 0; x < width; ++x) {
                output[x] = DecodePixel(row + x * size, buffer.format_);
            }
        }
    }
    return image;
}

/**
 * @brief Copies logical rows, preserving the destination's padding and overlapping sources.
 * @param destination Native raster with identical dimensions.
 */
void Image::CopyTo(Image& destination) const {
    auto storage = destination.Pixels();
    CopyTo({
        {reinterpret_cast<std::uint8_t*>(storage.data()), storage.size_bytes()},
        destination.Width(),
        destination.Height(),
        destination.RowBytes()
    });
}

/**
 * @brief Writes the image into an externally supplied pixel layout.
 * @param buffer Layout and destination storage of equal dimensions.
 */
void Image::CopyTo(PixelBuffer buffer) const {
    if (width_ != buffer.width_ || height_ != buffer.height_) {
        Detail::Fail<std::invalid_argument>(
            "Picasso pixel buffer dimensions differ from the image");
    }
    const auto size   = PixelWidth(buffer.format_);
    const auto stride = ValidateBuffer(buffer, size);
    if (Pixels().empty()) {
        return;
    }
    const bool native = IsNativeFormat(buffer.format_);
    if (native && stride == RowBytes() && StridePixels() == static_cast<std::size_t>(width_)) {
        std::memmove(buffer.bytes_.data(), Pixels().data(), Pixels().size_bytes());
        return;
    }
    const auto                   width       = static_cast<std::size_t>(width_);
    auto                         source      = Pixels();
    auto                         inputStride = StridePixels();
    std::vector<std::uint32_t>   snapshot;
    const auto                   sourceBytes = std::as_bytes(source);
    const std::less<const void*> before;
    if (before(sourceBytes.data(), buffer.bytes_.data() + buffer.bytes_.size()) &&
        before(buffer.bytes_.data(), sourceBytes.data() + sourceBytes.size())) {
        /*
         * Snapshot overlapping storage before any in-place format conversion or row shift.
         * Exact native views already contain the requested result.
         */
        if (native && stride == RowBytes() &&
            static_cast<const void*>(sourceBytes.data()) == buffer.bytes_.data()) {
            return;
        }
        snapshot.resize(width * static_cast<std::size_t>(height_));
        for (int y = 0; y < height_; ++y) {
            std::ranges::copy(source.subspan(y * inputStride, width), snapshot.begin() + y * width);
        }
        source      = snapshot;
        inputStride = width;
    }
    for (int y = 0; y < height_; ++y) {
        const auto input = source.subspan(static_cast<std::size_t>(y) * inputStride, width);
        auto*      row   = buffer.bytes_.data() + static_cast<std::size_t>(y) * stride;
        if (native) {
            std::memmove(row, input.data(), width * sizeof(std::uint32_t));
        } else if (buffer.format_ == PixelFormat::RGB565) {
            Detail::Export565(input, {row, width * 2});
        } else {
            for (std::size_t x = 0; x < width; ++x) {
                Detail::StorePixel(row + x * size, input[x], buffer.format_);
            }
        }
    }
}

}
