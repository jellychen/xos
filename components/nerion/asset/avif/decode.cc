/**
 * @file decode.cc
 * @brief Convert AVIF color and alpha planes into an NXR image in display orientation.
 */

#include "decode.h"
#include "vendor/libavif/include/avif/avif.h"

#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Number of bytes for a single RGBA8 texel.
 */
constexpr std::uint32_t kChannels = 4;

/**
 * @brief Reserve the final RGBA8 storage after checking both stride and allocation size.
 * @param width Output width in pixels.
 * @param height Output height in pixels.
 * @return Owned image and checked dimensions.
 */
Image AllocateImage(std::uint32_t width, std::uint32_t height) {
    Image image;
    // libavif accepts a 32-bit row stride, while NXR uses signed coordinates and size_t storage.
    if (!width || !height || width > std::numeric_limits<int>::max() / kChannels ||
        height > std::numeric_limits<int>::max() ||
        width > image.pixels_.max_size() / kChannels / height) {
        throw std::length_error("AVIF texture exceeds the image allocation limit");
    }
    image.size_ = {static_cast<int>(width), static_cast<int>(height)};
    image.pixels_.resize(static_cast<std::size_t>(width) * height * kChannels);
    return image;
}

/**
 * @brief Apply clean aperture, counterclockwise rotation, and mirroring in display order.
 * @param source Borrowed metadata describing the encoded image.
 * @param pixels Ownership of the decoded RGBA8 image.
 * @return Display pixels, reusing the input allocation for identity transforms.
 */
Image OrientImage(const avifImage& source, Image&& pixels) {
    // Crop after conversion so pixels at non-chroma-aligned boundaries use the same sampling.
    avifCropRect aperture{0, 0, source.width, source.height};
    if (source.transformFlags & AVIF_TRANSFORM_CLAP) {
        avifDiagnostics diagnostics{};
        if (!avifCropRectFromCleanApertureBox(
                &aperture, &source.clap, source.width, source.height, &diagnostics)) {
            throw std::runtime_error("Invalid AVIF texture clean aperture");
        }
    }
    const unsigned angle      = source.transformFlags & AVIF_TRANSFORM_IROT ? source.irot.angle : 0;
    const bool     mirrored   = source.transformFlags & AVIF_TRANSFORM_IMIR;
    const bool     transposed = angle % 2;
    // The common path retains the image filled by the YUV converter.
    if (angle == 0 && !mirrored && aperture.width == source.width &&
        aperture.height == source.height) {
        return std::move(pixels);
    }
    const auto width  = transposed ? aperture.height : aperture.width;
    const auto height = transposed ? aperture.width : aperture.height;
    auto       output = AllocateImage(width, height);

    // Walk contiguous output rows, mapping each texel back through mirror, rotation, and crop.
    for (std::uint32_t y = 0; y < height; ++y) {
        const auto row = mirrored && source.imir.axis == 0 ? height - 1 - y : y;
        for (std::uint32_t x = 0; x < width; ++x) {
            const auto column = mirrored && source.imir.axis == 1 ? width - 1 - x : x;
            auto       sx     = column;
            auto       sy     = row;
            switch (angle) {
            case 1:
                sx = aperture.width - 1 - row;
                sy = column;
                break;
            case 2:
                sx = aperture.width - 1 - column;
                sy = aperture.height - 1 - row;
                break;
            case 3:
                sx = row;
                sy = aperture.height - 1 - column;
                break;
            default: break;
            }
            const auto from =
                (static_cast<std::size_t>(aperture.y + sy) * source.width + aperture.x + sx) *
                kChannels;
            const auto to = (static_cast<std::size_t>(y) * width + x) * kChannels;
            std::memcpy(output.pixels_.data() + to, pixels.pixels_.data() + from, kChannels);
        }
    }
    return output;
}

/**
 * @brief Report a non-success AVIF operation with the result provided by its decoder.
 * @param result Status from parsing, decoding or converting AVIF data.
 * @param stage Operation attempted before validating the status.
 */
void Check(avifResult result, const char* stage) {
    if (result != AVIF_RESULT_OK) {
        throw std::runtime_error(
            std::string("Could not ") + stage + " AVIF texture: " + avifResultToString(result));
    }
}

}  // namespace

/**
 * @brief Detect the compatible AVIF brands using the same parser as the full decoder.
 * @param bytes Compressed texture input.
 * @return Whether the input has an AVIF file type.
 */
bool IsAvif(std::span<const std::uint8_t> bytes) noexcept {
    const avifROData data{bytes.data(), bytes.size()};
    return bytes.size() >= 12 && avifPeekCompatibleFileType(&data);
}

/**
 * @brief Parse and convert the first usable AVIF image.
 * @param bytes Complete native image container.
 * @return Shared texture format pixels, ready for transfer to any rendering backend.
 */
Image DecodeAvif(std::span<const std::uint8_t> bytes) {
    const std::unique_ptr<avifDecoder, decltype(&avifDecoderDestroy)> decoder{
        avifDecoderCreate(), avifDecoderDestroy};
    if (!decoder) {
        throw std::bad_alloc();
    }
    // The application can schedule textures in parallel. Keep each decode on its current worker.
    decoder->maxThreads = 1;
    decoder->ignoreExif = AVIF_TRUE;
    decoder->ignoreXMP  = AVIF_TRUE;
    Check(avifDecoderSetIOMemory(decoder.get(), bytes.data(), bytes.size()), "open");
    Check(avifDecoderParse(decoder.get()), "parse");
    Check(avifDecoderNextImage(decoder.get()), "decode");

    const auto&  source = *decoder->image;
    auto         pixels = AllocateImage(source.width, source.height);
    avifRGBImage rgba{};
    avifRGBImageSetDefaults(&rgba, &source);
    rgba.format             = AVIF_RGB_FORMAT_RGBA;
    rgba.depth              = 8;
    rgba.alphaPremultiplied = AVIF_FALSE;
    rgba.pixels             = pixels.pixels_.data();
    rgba.rowBytes           = source.width * kChannels;
    // libavif performs the coded range and matrix conversion. The material assigns the GPU
    // transfer function, independently for color and data bindings.
    Check(avifImageYUVToRGB(&source, &rgba), "convert");
    return OrientImage(source, std::move(pixels));
}

}  // namespace XOS::Nerion::Detail
