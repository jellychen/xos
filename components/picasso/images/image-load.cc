/**
 * @file image-load.cc
 * @brief Optional decoding adapter for an externally supplied stb_image header.
 */

#include "image.h"
#include "../core/failure.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_SIMD
#if __has_include(<stb_image.h>)
#include <stb_image.h>
#else
#include <stb/stb_image.h>
#endif

#include <limits>
#include <stdexcept>
#include <vector>

#if defined(XOS_PICASSO_HAS_FILE_IO)
#include <fstream>
#endif

namespace XOS::Picasso {

/**
 * @brief Validates and decodes a compressed image into a native premultiplied raster.
 * @param bytes Complete encoded image data.
 * @return Owned decoded raster.
 * @throws std::invalid_argument If the content is unsupported or corrupt.
 * @throws std::length_error If the encoded byte count exceeds the decoder range.
 */
std::unique_ptr<Image> Image::Decode(std::span<const std::uint8_t> bytes) {
    if (bytes.empty()) {
        Detail::Fail<std::invalid_argument>("Picasso cannot decode an empty image");
    }
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        Detail::Fail<std::length_error>("Picasso encoded image exceeds the decoder size range");
    }
    int width    = 0;
    int height   = 0;
    int channels = 0;
    using Pixels = std::unique_ptr<stbi_uc, decltype(&stbi_image_free)>;
    const Pixels pixels(
        stbi_load_from_memory(
            bytes.data(),
            static_cast<int>(bytes.size()),
            &width,
            &height,
            &channels,
            STBI_rgb_alpha),
        stbi_image_free);
    if (!pixels) {
        Detail::Fail<std::invalid_argument>("Picasso image data is corrupt or unsupported");
    }
    const auto count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    return FromRgba(width, height, {pixels.get(), count * 4});
}

#if defined(XOS_PICASSO_HAS_FILE_IO)
/**
 * @brief Reads an encoded image from a platform-native filesystem path.
 * @param path Path to a complete image file.
 * @return Owned decoded raster.
 * @throws std::runtime_error If the file cannot be opened or fully read.
 * @throws std::length_error If the file exceeds the decoder size range.
 */
std::unique_ptr<Image> Image::Load(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) {
        Detail::Fail<std::runtime_error>("Picasso could not open the image file");
    }
    const auto size = input.tellg();
    if (size < 0) {
        Detail::Fail<std::runtime_error>("Picasso could not determine image file size");
    }
    if (size > std::numeric_limits<int>::max()) {
        Detail::Fail<std::length_error>("Picasso image file exceeds the decoder size range");
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!input.seekg(0) ||
        !input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) {
        Detail::Fail<std::runtime_error>("Picasso could not read the complete image file");
    }
    return Decode(bytes);
}
#endif

}
