/**
 * @file texture.cc
 * @brief Owns source texture pixels and dispatches to the raster and KTX2 decoders.
 */

#include "texture.h"
#include "../asset/image/decode-hdr.h"
#include "../asset/image/decode-jpeg.h"
#include "../asset/image/ultra-hdr.h"
#include "../core/inflate-zlib.h"
#include "../core/half-radiance.h"

// Isolate stb_image symbols from applications linking their own stb_image implementation.
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_HDR
#define STBI_ONLY_GIF
#define STBI_ONLY_TGA
#include <stb/stb_image.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <glm/gtc/packing.hpp>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Check the pixel byte count before sharing RGBA8 storage with a device.
 * @param image Image to validate, with dimensions in pixels.
 * @throws std::invalid_argument If the extent does not describe the supplied bytes.
 */
void ValidateImage(const Image& image) {
    // Check dimensions and products before the device can use the extent for a copy.
    const auto [width, height] = image.size_;
    if (width <= 0 || height <= 0 ||
        static_cast<std::size_t>(width) > std::numeric_limits<std::size_t>::max() / 4 / height ||
        image.pixels_.size() != static_cast<std::size_t>(width) * height * 4) {
        throw std::invalid_argument("Texture requires a complete RGBA8 image");
    }
}

/**
 * @brief Read an encoded image while enforcing stb_image's signed input length.
 * @param path Local filesystem path for this operation.
 * @return The decoded image pixels in row order.
 */
std::vector<std::uint8_t> ReadImage(const std::filesystem::path& path) {
    std::ifstream        file(path, std::ios::binary | std::ios::ate);
    const std::streamoff length = file.tellg();
    if (length <= 0 || length > std::numeric_limits<int>::max()) {
        throw std::runtime_error("Image file is unavailable, empty, or exceeds the decoder limit");
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(length))) {
        throw std::runtime_error("Could not read the complete image file");
    }
    return bytes;
}

}  // namespace

/**
 * @brief Inflate a complete stream into a caller-sized destination or throw on size mismatch.
 * @param source Complete compressed zlib stream to decode.
 * @param destination Writable output span sized to the expected decoded byte count.
 */
void Detail::InflateZlib(
    std::span<const std::uint8_t> source,
    std::span<std::uint8_t>       destination) {
    constexpr auto maxLength = static_cast<std::size_t>(std::numeric_limits<int>::max());
    if (source.size() > maxLength || destination.size() > maxLength) {
        throw std::invalid_argument("Compressed asset array exceeds the decoder limit");
    }
    const auto decoded = stbi_zlib_decode_buffer(
        reinterpret_cast<char*>(destination.data()),
        static_cast<int>(destination.size()),
        reinterpret_cast<const char*>(source.data()),
        static_cast<int>(source.size()));
    if (decoded != static_cast<int>(destination.size())) {
        throw std::invalid_argument("Compressed asset array does not match its declared size");
    }
}

/**
 * @brief Check the pixel byte count, guarding against multiplication overflow.
 * @param image Image resource accessed by the operation.
 * @param colorSpace Color encoding associated with the source or output.
 * @param sampling Sampling parameters used for the texture.
 */
Texture::Texture(Image&& image, TextureColorSpace colorSpace, const TextureSampling& sampling)
    : image_(std::move(image)), color_space_(colorSpace), sampling_(sampling) {
    ValidateImage(image_);
}

/**
 * @brief Retain an immutable copy of a caller-owned RGBA8 image.
 * @param image Image to upload, export or replace in the current operation.
 * @param colorSpace Encoding used to interpret the source image channels.
 * @param sampling Filtering and wrapping to retain with the texture.
 */
Texture::Texture(const Image& image, TextureColorSpace colorSpace, const TextureSampling& sampling)
    : Texture(Image{image}, colorSpace, sampling) {
}

/**
 * @brief Retain a validated, linear, single-level RGBA16F texture.
 * @param size Width and height in pixels.
 * @param pixels Interleaved top-down binary16 texels.
 */
Texture::Texture(PixelSize size, std::vector<std::uint16_t>&& pixels) noexcept
    : image_{size, {}}, rgba16f_(std::move(pixels)), color_space_(TextureColorSpace::LINEAR) {
}

/**
 * @brief Validate the half-float level before making it available to native upload paths.
 * @param size Texture extent in pixels.
 * @param pixels Interleaved binary16 samples in RGBA order.
 * @return Shared immutable texture with edge-clamped linear sampling.
 */
std::shared_ptr<const Texture> Texture::FromRgba16f(
    PixelSize                    size,
    std::vector<std::uint16_t>&& pixels) {
    return FromRgba16f(size, std::move(pixels), TextureSampling{});
}

/**
 * @brief Keep the requested sampler when adopting a single floating-point level.
 * @param size Texture extent in pixels.
 * @param pixels Interleaved binary16 samples in RGBA order.
 * @param sampling Base-level sampling state shared by all native backends.
 * @return A texture that owns the supplied storage without copying the texels.
 */
std::shared_ptr<const Texture> Texture::FromRgba16f(
    PixelSize                    size,
    std::vector<std::uint16_t>&& pixels,
    const TextureSampling&       sampling) {
    const auto [width, height] = size;

    /*
     * Check dimensions before computing the expected number of channel words.
     */
    if (width <= 0 || height <= 0 ||
        std::size_t(width) > std::numeric_limits<std::size_t>::max() / 4 / std::size_t(height) ||
        pixels.size() != std::size_t(width) * height * 4) {
        throw std::invalid_argument("Texture requires a complete RGBA16F image");
    }
    if (sampling.mipmap_ != TextureSampling::Mipmap::NONE) {
        throw std::invalid_argument("A single RGBA16F level requires a non-mipmapped sampler");
    }
    auto texture       = std::shared_ptr<Texture>{new Texture(size, std::move(pixels))};
    texture->sampling_ = sampling;
    return texture;
}

/**
 * @brief Adopt the validated levels without another pixel allocation.
 * @param images Contiguous mip levels beginning with the base image.
 * @param colorSpace Transfer function of the supplied RGB channels.
 * @param sampling Filtering and addressing used on all levels.
 */
Texture::Texture(
    std::vector<Image>&&   images,
    TextureColorSpace      colorSpace,
    const TextureSampling& sampling)
    : mip_images_(std::move(images)), color_space_(colorSpace), sampling_(sampling) {
}

/**
 * @brief Validate authored levels before handing their storage to the renderer.
 * @param images Consecutive levels including the largest image.
 * @param colorSpace Transfer function of each level's RGB channels.
 * @param sampling Filtering and addressing retained by the immutable texture.
 * @return Shared texture holding the validated levels.
 */
std::shared_ptr<const Texture> Texture::FromMipImages(
    std::vector<Image>&&   images,
    TextureColorSpace      colorSpace,
    const TextureSampling& sampling) {
    if (images.empty()) {
        throw std::invalid_argument("A mip chain requires a base image");
    }
    ValidateImage(images.front());
    // Match GPU level extents, including non-power-of-two sizes and rectangular tails.
    auto size = images.front().size_;
    for (const auto& image : std::span{images}.subspan(1)) {
        if (size == PixelSize{1, 1}) {
            throw std::invalid_argument("Mip chain has extra levels after its smallest image");
        }
        size = {std::max(1, size.width_ / 2), std::max(1, size.height_ / 2)};
        if (image.size_ != size) {
            throw std::invalid_argument("Mip image extent must halve the preceding level");
        }
        ValidateImage(image);
    }
    // Non-mipmapped samplers can never use the lower levels on any backend.
    if (sampling.mipmap_ == TextureSampling::Mipmap::NONE) {
        images.resize(1);
    }
    return std::shared_ptr<const Texture>{new Texture(std::move(images), colorSpace, sampling)};
}

/**
 * @brief Retain source storage and precompute the glTF scale-rotation-translation transform.
 * @param source Original immutable owner of the texture image and sampler.
 * @param coordinates Validated UV channel and affine transform.
 */
Texture::Texture(
    const std::shared_ptr<const Texture>& source,
    const TextureCoordinates&             coordinates)
    : color_space_(source->ColorSpace()), source_(source), coordinates_(coordinates) {
    const float cosine = std::cos(coordinates.rotation_);
    const float sine   = std::sin(coordinates.rotation_);
    uv_transform_      = {
        cosine * coordinates.scale_.x_,
        -sine * coordinates.scale_.y_,
        coordinates.offset_.x_,
        static_cast<float>(coordinates.channel_),
        sine * coordinates.scale_.x_,
        cosine * coordinates.scale_.y_,
        coordinates.offset_.y_,
        0,
    };
}

/**
 * @brief Apply independent coordinates while retaining one native image cache key.
 * @param texture Borrowed texture or coordinate view.
 * @param coordinates Replacement channel and transform.
 * @return Shared image owner or a new coordinate view over that owner.
 * @throws std::invalid_argument When the texture or its coordinates are invalid.
 */
std::shared_ptr<const Texture> Texture::WithCoordinates(
    const std::shared_ptr<const Texture>& texture,
    const TextureCoordinates&             coordinates) {
    if (!texture || coordinates.channel_ > 3 || !std::isfinite(coordinates.rotation_) ||
        !std::isfinite(coordinates.offset_.x_) || !std::isfinite(coordinates.offset_.y_) ||
        !std::isfinite(coordinates.scale_.x_) || !std::isfinite(coordinates.scale_.y_)) {
        throw std::invalid_argument(
            "Texture coordinates require a finite transform and channel 0–3");
    }
    const auto& source = ImageSource(texture);
    if (coordinates.channel_ == 0 && coordinates.rotation_ == 0 && coordinates.offset_.x_ == 0 &&
        coordinates.offset_.y_ == 0 && coordinates.scale_.x_ == 1 && coordinates.scale_.y_ == 1) {
        return source;
    }
    return std::shared_ptr<const Texture>{new Texture(source, coordinates)};
}

/**
 * @brief Validate the encoded span, decode from memory, and transfer the pixels into an Image.
 * @param bytes View of the source data to read or upload.
 * @param colorSpace Color encoding associated with the source or output.
 * @param sampling Sampling parameters used for the texture.
 * @return Owned texture decoded from the encoded image bytes.
 */
std::shared_ptr<const Texture> Texture::FromEncoded(
    std::span<const std::uint8_t> bytes,
    TextureColorSpace             colorSpace,
    const TextureSampling&        sampling) {
    if (bytes.empty() || bytes.size() > std::numeric_limits<int>::max()) {
        throw std::invalid_argument("Encoded texture must contain between 1 and INT_MAX bytes");
    }
#if !defined(NXR_RENDER_DISABLE_KTX2)
    if (Detail::IsKtx2(bytes)) {
        // Keep authored levels when sampled. Avoid decoding unused levels for non-mip samplers.
        return FromMipImages(
            Detail::DecodeKtx2(bytes, sampling.mipmap_ != TextureSampling::Mipmap::NONE),
            colorSpace,
            sampling);
    }
#endif
#if !defined(NXR_RENDER_DISABLE_WEBP)
    if (Detail::IsWebp(bytes)) {
        return std::make_shared<const Texture>(Detail::DecodeWebp(bytes), colorSpace, sampling);
    }
#endif
#if !defined(NXR_RENDER_DISABLE_AVIF)
    if (Detail::IsAvif(bytes)) {
        return std::make_shared<const Texture>(Detail::DecodeAvif(bytes), colorSpace, sampling);
    }
#endif
    if (stbi_is_hdr_from_memory(bytes.data(), static_cast<int>(bytes.size()))) {
        throw std::invalid_argument(
            "Load HDR pixels with Texture::LoadHdr or a filtered sky with Environment::LoadHdr");
    }

    // stb_image returns a top-down RGBA8 buffer and writes the decoded dimensions here.
    PixelSize                                                  size{};
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels{
        stbi_load_from_memory(
            bytes.data(),
            static_cast<int>(bytes.size()),
            &size.width_,
            &size.height_,
            nullptr,
            STBI_rgb_alpha),
        stbi_image_free};
    if (!pixels) {
        // The reason is local to the decode call on this thread.
        const char* reason = stbi_failure_reason();
        throw std::runtime_error(
            std::string("Could not decode raster texture: ") + (reason ? reason : "unknown error"));
    }

    // Reuse the validated dimensions from stb_image's allocation.
    const auto count = static_cast<std::size_t>(size.width_) * size.height_ * STBI_rgb_alpha;
    return std::make_shared<const Texture>(
        Image{
            size, {pixels.get(), pixels.get() + count}
    },
        colorSpace,
        sampling);
}

/**
 * @brief Read the complete file into a bounded byte span and reuse the memory decoder.
 * @param path Local filesystem path for this operation.
 * @param colorSpace Color encoding associated with the source or output.
 * @param sampling Sampling parameters used for the texture.
 * @return Owned texture loaded from the supplied image path.
 */
std::shared_ptr<const Texture> Texture::Load(
    const std::filesystem::path& path,
    TextureColorSpace            colorSpace,
    const TextureSampling&       sampling) {
    return FromEncoded(ReadImage(path), colorSpace, sampling);
}

/**
 * @brief Retain original panorama texels for subsequent shader graph projection.
 * @param path Local Radiance RGBE or Ultra HDR JPEG panorama.
 * @return Unfiltered linear RGBA16F image.
 * @throws std::invalid_argument For unsupported image data.
 * @throws std::runtime_error For I/O errors or invalid radiance.
 */
std::shared_ptr<const Texture> Texture::LoadHdr(const std::filesystem::path& path) {
    const auto                 image = Detail::DecodeHdrImage(path);
    const auto                 count = std::size_t(image.size_.width_) * image.size_.height_;
    std::vector<std::uint16_t> pixels;
    pixels.reserve(count * 4);
    const auto  alpha  = glm::packHalf1x16(1.f);
    const auto* source = image.pixels_.get();
    /*
     * Keep the full linear range through decoding. Only the conversion to
     * the texture's binary16 storage needs a finite upper bound.
     */
    for (std::size_t i = 0; i < count; ++i) {
        for (int channel = 0; channel < 3; ++channel) {
            const float value = *source++;
            if (!std::isfinite(value) || value < 0.f) {
                throw std::runtime_error("Invalid HDR texture radiance");
            }
            pixels.push_back(glm::packHalf1x16(std::min(value, 65504.f)));
        }
        pixels.push_back(alpha);
    }
    return FromRgba16f(image.size_, std::move(pixels));
}

/**
 * @brief Decode one JPEG span into RGB using the renderer's existing raster decoder.
 * @param jpeg Complete compressed JPEG data from the primary or auxiliary image.
 * @return Decoder-owned pixels and their dimensions.
 */
Detail::JpegPixels Detail::DecodeJpegRgb(std::span<const std::uint8_t> jpeg) {
    // Accept only a JPEG and verify the signed byte count expected by stb_image.
    if (jpeg.size() < 2 || jpeg[0] != 0xff || jpeg[1] != 0xd8 ||
        jpeg.size() > std::size_t(std::numeric_limits<int>::max())) {
        throw std::invalid_argument("Expected a complete JPEG image");
    }
    PixelSize                                                 size;
    std::unique_ptr<std::uint8_t, decltype(&stbi_image_free)> pixels{
        stbi_load_from_memory(
            jpeg.data(), int(jpeg.size()), &size.width_, &size.height_, nullptr, STBI_rgb),
        stbi_image_free};
    if (!pixels || size.width_ <= 0 || size.height_ <= 0) {
        throw std::runtime_error("Unable to decode an Ultra HDR JPEG image");
    }
    return {size, std::move(pixels)};
}

/**
 * @brief Decode a Radiance RGBE or Ultra HDR JPEG file into top-down linear RGB.
 * @param path Local HDR panorama path.
 * @param mode Source interpretation for RGBE and Ultra HDR JPEG files.
 * @return Decoded dimensions and owned float pixels.
 */
Detail::HdrImage Detail::DecodeHdrImage(const std::filesystem::path& path, HdrDecodeMode mode) {
    const auto bytes = ReadImage(path);
    // JPEG requires two separate decodes and its gain metadata. RGBE already stores radiance.
    if (bytes.size() >= 2 && bytes[0] == 0xff && bytes[1] == 0xd8) {
        return DecodeUltraHdr(bytes, mode);
    }
    const auto count = static_cast<int>(bytes.size());
    if (!stbi_is_hdr_from_memory(bytes.data(), count)) {
        throw std::invalid_argument("Expected a Radiance HDR or an Ultra HDR JPEG panorama");
    }
    PixelSize                                          size;
    std::unique_ptr<float, decltype(&stbi_image_free)> pixels{
        stbi_loadf_from_memory(bytes.data(), count, &size.width_, &size.height_, nullptr, STBI_rgb),
        stbi_image_free};
    if (!pixels) {
        throw std::runtime_error("Unable to decode HDR panorama");
    }
    if (mode == HdrDecodeMode::THREE_JS_R187) {
        // stb represents the RGBE mantissa over 256. The reference uses 255 and uploads FP16.
        constexpr double kReferenceScale = 256.0 / 255.0;
        const auto       channels        = std::size_t(size.width_) * size.height_ * 3;
        for (auto& channel : std::span{pixels.get(), channels}) {
            channel = TruncateHalfRadiance(static_cast<float>(channel * kReferenceScale));
        }
    }
    return {size, std::move(pixels)};
}

/**
 * @brief Build an opaque RGBA diagnostic image with alternating light and dark cells.
 * @param colorSpace Color encoding associated with the source or output.
 * @param cells Number of checkerboard cells along one side.
 * @param pixelsPerCell Pixel size of each checkerboard cell.
 * @return Owned texture containing the generated checkerboard.
 */
std::shared_ptr<const Texture>
Texture::Checkerboard(int cells, int pixelsPerCell, TextureColorSpace colorSpace) {
    if (cells <= 0 || pixelsPerCell <= 0 || cells > 4096 / pixelsPerCell) {
        throw std::invalid_argument("Checkerboard dimensions exceed 4096 pixels");
    }
    // Total texture size along either axis.
    const int extent = cells * pixelsPerCell;
    // Destination RGBA image filled directly by the loops below.
    Image image{
        {extent, extent},
        std::vector<std::uint8_t>(static_cast<std::size_t>(extent) * extent * 4)
    };
    for (int y = 0; y < extent; ++y) {
        for (int x = 0; x < extent; ++x) {
            // Shared RGB value selected by checkerboard parity.
            const auto value = static_cast<std::uint8_t>(
                (x / pixelsPerCell + y / pixelsPerCell) % 2 == 0 ? 255 : 70);
            // First byte of the current pixel.
            const auto offset         = (static_cast<std::size_t>(y) * extent + x) * 4;
            image.pixels_[offset]     = value;
            image.pixels_[offset + 1] = value;
            image.pixels_[offset + 2] = value;
            image.pixels_[offset + 3] = 255;
        }
    }
    return std::make_shared<const Texture>(std::move(image), colorSpace);
}

}  // namespace XOS::Nerion
