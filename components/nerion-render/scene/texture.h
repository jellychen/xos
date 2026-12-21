/**
 * @file texture.h
 * @brief Immutable CPU texture data uploaded lazily by each rendering device that uses it.
 */

#ifndef NXR_RENDER_SCENE_TEXTURE_H
#define NXR_RENDER_SCENE_TEXTURE_H

#include "../core/image.h"
#include "texture-color-space.h"
#include "texture-coordinates.h"
#include "texture-sampling.h"

#include <any>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>

namespace XOS::Nerion {

/**
 * @brief Immutable CPU texture data uploaded lazily by each rendering device that uses it.
 */
class Texture final {
public:

    /**
     * @brief Take ownership of a complete RGBA8 image.
     * @param image RGBA8 source image with a complete pixel array.
     * @param colorSpace Encoding of the RGB bytes. Alpha is always linear.
     */
    explicit Texture(
        Image&&                image,
        TextureColorSpace      colorSpace = TextureColorSpace::LINEAR,
        const TextureSampling& sampling   = {});

    /**
     * @brief Retain an immutable copy of a caller-owned RGBA8 image.
     */
    explicit Texture(
        const Image&           image,
        TextureColorSpace      colorSpace = TextureColorSpace::LINEAR,
        const TextureSampling& sampling   = {});

    /**
     * @brief Decode PNG, JPEG, GIF, TGA, WebP, AVIF or 2D Basis Universal KTX2 from memory.
     * @details For GIF input, return the first displayed frame as a static texture.
     * @param bytes Complete encoded image. The memory is borrowed only during the call.
     * @param colorSpace RGB encoding. Choose SRGB for base-color and emissive textures.
     * @param sampling Filtering and addressing used at upload. A non-mipmapped sampler reads
     * only the base level of an encoded mip chain.
     * @return Shared RGBA8 texture with top-down rows and straight alpha.
     * @throws std::invalid_argument If the encoded buffer is empty or exceeds the decoder limit.
     * @throws std::runtime_error If the image cannot be decoded.
     */
    [[nodiscard]] static std::shared_ptr<const Texture> FromEncoded(
        std::span<const std::uint8_t> bytes,
        TextureColorSpace             colorSpace = TextureColorSpace::SRGB,
        const TextureSampling&        sampling   = {});

    /**
     * @brief Load unfiltered HDR source pixels for an environment texture node.
     * @param path Local Radiance RGBE or Ultra HDR JPEG panorama.
     * @return Top-down linear RGBA16F texture with alpha one.
     * @throws std::invalid_argument For unsupported image data.
     * @throws std::runtime_error For file or decoding errors.
     */
    [[nodiscard]] static std::shared_ptr<const Texture> LoadHdr(const std::filesystem::path& path);

    /**
     * @brief Read a PNG, JPEG, GIF, TGA, WebP, AVIF or 2D Basis Universal KTX2 texture.
     * @see FromEncoded for the handling of GIF frames.
     * @param path Local image path.
     * @param colorSpace RGB encoding. Choose LINEAR for normal, occlusion, and metallic-roughness
     * maps.
     * @param sampling Filtering and addressing to retain with the texture.
     * @return Shared RGBA8 texture with top-down rows and straight alpha.
     * @throws std::runtime_error If the file cannot be read or the image cannot be decoded.
     */
    [[nodiscard]] static std::shared_ptr<const Texture> Load(
        const std::filesystem::path& path,
        TextureColorSpace            colorSpace = TextureColorSpace::SRGB,
        const TextureSampling&       sampling   = {});

    /**
     * @brief Take ownership of a supplied RGBA8 mip chain, starting at level zero.
     * @param images Consecutive levels with each dimension halved down to at least one texel.
     * @param colorSpace Encoding of the RGB bytes at every level. Alpha is always linear.
     * @param sampling Filtering and addressing to use with the supplied levels.
     * @return Shared texture with immutable authored levels, valid for upload on any device.
     * @throws std::invalid_argument If the chain has missing, extra, or incomplete levels.
     */
    [[nodiscard]] static std::shared_ptr<const Texture> FromMipImages(
        std::vector<Image>&&   images,
        TextureColorSpace      colorSpace,
        const TextureSampling& sampling);

    /**
     * @brief Take ownership of a single-level linear RGBA16F image, for example an HDR atlas.
     * @param size Width and height in pixels.
     * @param pixels Top-down, interleaved RGBA encoded as IEEE binary16 words.
     * @return An immutable floating-point texture with linear filtering and edge clamping.
     * @throws std::invalid_argument If the extent and texel storage disagree.
     */
    [[nodiscard]] static std::shared_ptr<const Texture> FromRgba16f(
        PixelSize                    size,
        std::vector<std::uint16_t>&& pixels);

    /**
     * @brief Adopt linear RGBA16F texels with explicit filtering and wrapping.
     * @param size Width and height of the supplied base level.
     * @param pixels Top-down binary16 texels in RGBA order.
     * @param sampling Sampler state. Only the base level is available.
     * @return An immutable texture retaining the chosen minification and magnification filters.
     * @throws std::invalid_argument If the extent and storage disagree or mipmaps are requested.
     */
    [[nodiscard]] static std::shared_ptr<const Texture> FromRgba16f(
        PixelSize                    size,
        std::vector<std::uint16_t>&& pixels,
        const TextureSampling&       sampling);

    /**
     * @brief Borrow the original byte image for the lifetime of the texture.
     * @return Full-resolution RGBA8 image. RGBA16F textures expose their extent here and supply
     *         their pixel storage through PixelBytes().
     */
    [[nodiscard]] const Image& GetImage() const noexcept {
        const auto& owner = source_ ? *source_ : *this;
        return owner.mip_images_.empty() ? owner.image_ : owner.mip_images_.front();
    }

    /**
     * @brief Identify native half-float texels before configuring a device upload.
     * @return True for linear RGBA16F storage, or false for RGBA8.
     */
    [[nodiscard]] bool IsRgba16f() const noexcept {
        return !(source_ ? source_->rgba16f_ : rgba16f_).empty();
    }

    /**
     * @brief Borrow the contiguous base-level upload bytes in the texture's native format.
     * @return Four bytes per RGBA8 texel or eight bytes per RGBA16F texel.
     */
    [[nodiscard]] std::span<const std::byte> PixelBytes() const noexcept {
        const auto& owner = source_ ? *source_ : *this;
        if (!owner.rgba16f_.empty()) {
            return std::as_bytes(std::span{owner.rgba16f_});
        }
        return std::as_bytes(std::span{owner.GetImage().pixels_});
    }

    /**
     * @brief Borrow the supplied levels for the lifetime of the texture, including level zero.
     * @return Empty when the device should generate levels from GetImage as required.
     */
    [[nodiscard]] std::span<const Image> MipImages() const noexcept {
        return source_ ? source_->mip_images_ : mip_images_;
    }

    /**
     * @brief Return the RGB encoding used to select a GPU texture format.
     * @return Source RGB encoding.
     */
    [[nodiscard]] TextureColorSpace ColorSpace() const noexcept {
        return source_ ? source_->color_space_ : color_space_;
    }

    /**
     * @brief Return the original texture's minification, magnification and addressing modes.
     */
    [[nodiscard]] const TextureSampling& Sampling() const noexcept {
        return source_ ? source_->sampling_ : sampling_;
    }

    /**
     * @brief Create a coordinate view of the same immutable pixels and sampler.
     * @param texture Existing texture or coordinate view.
     * @param coordinates Channel and transform to apply instead of the previous coordinates.
     * @return New view, or the underlying texture when the requested transform is identity.
     * @throws std::invalid_argument If the source is empty or the coordinates are unsupported.
     */
    [[nodiscard]] static std::shared_ptr<const Texture> WithCoordinates(
        const std::shared_ptr<const Texture>& texture,
        const TextureCoordinates&             coordinates);

    /**
     * @brief Return the selected channel and transform of this binding.
     * @return Immutable settings for sampling this texture in a material.
     */
    [[nodiscard]] const TextureCoordinates& Coordinates() const noexcept {
        return coordinates_;
    }

    /**
     * @brief Return the packed transform used by the GPU. The first row carries the UV channel.
     * @return Two four-float rows with coefficients, translations, and routing metadata.
     */
    [[nodiscard]] const std::array<float, 8>& UvTransform() const noexcept {
        return uv_transform_;
    }

    /**
     * @brief Resolve a binding to the owner used for caching its GPU image.
     * @param texture Borrowed source, view, or empty binding.
     * @return Borrowed owner valid while the texture argument remains alive.
     */
    [[nodiscard]] static const std::shared_ptr<const Texture>& ImageSource(
        const std::shared_ptr<const Texture>& texture) noexcept {
        return texture && texture->source_ ? texture->source_ : texture;
    }

    /**
     * @brief Generate a diagnostic checkerboard with cells² squares, each pixelsPerCell pixels
     * wide.
     * @param cells Number of cells per axis.
     * @param pixelsPerCell Pixel extent of one cell.
     * @param colorSpace Encoding assigned to the generated RGB bytes.
     * @return Repeatable diagnostic texture.
     */
    [[nodiscard]] static std::shared_ptr<const Texture> Checkerboard(
        int               cells         = 8,
        int               pixelsPerCell = 8,
        TextureColorSpace colorSpace    = TextureColorSpace::LINEAR);

    /**
     * @brief Optional application data. Starts empty and is ignored by the renderer.
     * @details Assign through a shared const handle. Read with std::any_cast<T>(&user_data_).
     */
    mutable std::any user_data_{};

private:

    /**
     * @brief Retain a validated half-float level without copying its pixels into byte storage.
     * @param size Width and height in pixels.
     * @param pixels Binary16 texels retained until the texture and its coordinate views expire.
     */
    Texture(PixelSize size, std::vector<std::uint16_t>&& pixels) noexcept;

    /**
     * @brief Store a validated mip chain without duplicating the base-level pixels.
     * @param images Validated levels from largest to smallest.
     * @param colorSpace Encoding of RGB bytes in each level.
     * @param sampling Filtering and addressing to retain.
     */
    Texture(
        std::vector<Image>&&   images,
        TextureColorSpace      colorSpace,
        const TextureSampling& sampling);

    /**
     * @brief Store a new sampling view without duplicating the source image.
     * @param source Original image owner, without coordinate indirection.
     * @param coordinates Validated UV channel and transform.
     */
    Texture(const std::shared_ptr<const Texture>& source, const TextureCoordinates& coordinates);

    /**
     * @brief Device-independent source bytes.
     */
    Image image_;

    /**
     * @brief Optional half-float storage. The byte image then carries the same extent only.
     */
    std::vector<std::uint16_t> rgba16f_;

    /**
     * @brief Authored mip chain, including level zero. Empty for single-image CPU storage.
     */
    std::vector<Image> mip_images_;

    /**
     * @brief Transfer function applied by the device sampler.
     */
    TextureColorSpace color_space_;

    /**
     * @brief Device-independent sampler controls used for lazy upload.
     */
    TextureSampling sampling_;

    /**
     * @brief Underlying image owner. Empty on textures that hold their own pixels.
     */
    std::shared_ptr<const Texture> source_;

    /**
     * @brief Material-specific coordinate settings for this binding.
     */
    TextureCoordinates coordinates_;

    /**
     * @brief Affine coefficients cached once instead of evaluating trigonometry per draw.
     */
    std::array<float, 8> uv_transform_{1, 0, 0, 0, 0, 1, 0, 0};
};

}  // namespace XOS::Nerion
#endif
