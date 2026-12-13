/**
 * @file image.h
 * @brief Owned CPU raster target with tightly packed premultiplied ARGB pixels.
 */

#ifndef XOS_PICASSO_IMAGES_IMAGE_H
#define XOS_PICASSO_IMAGES_IMAGE_H

#include "pixel-buffer.h"

#include <optional>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#if defined(XOS_PICASSO_HAS_FILE_IO)
#include <filesystem>
#endif

namespace XOS::Picasso {

namespace Detail {
struct VerifiedBlur;
}

/**
 * @brief Owns an upper-left-origin raster target with stable pixel storage.
 * @details Pixels are native-endian 0xAARRGGBB words with premultiplied channels.
 * External synchronization is required when pixel access is shared.
 */
class Image {
public:

    /**
     * @brief Creates a transparent image with stable, tightly packed rows.
     * @param width Pixel width, nonnegative.
     * @param height Pixel height, nonnegative.
     * @param filterCacheBytes Maximum visible pixel bytes retained for verified filter reuse.
     * Zero disables retention. Storage is allocated only after repeated use.
     * @throws std::length_error If dimensions are negative or exceed storage limits.
     * @throws std::bad_alloc If the pixel allocation fails.
     */
    Image(int width, int height, std::size_t filterCacheBytes = 8 * 1024 * 1024);

    /**
     * @brief Creates an image from tightly packed straight-alpha RGBA bytes.
     * @param width Pixel width.
     * @param height Pixel height.
     * @param rgba Four RGBA bytes per pixel in row-major order.
     * @return Owned image with native premultiplied pixels.
     * @throws std::invalid_argument If the byte count does not match the dimensions.
     */
    [[nodiscard]] static std::unique_ptr<Image>
    FromRgba(int width, int height, std::span<const std::uint8_t> rgba);

    /**
     * @brief Copies a strided pixel buffer into native premultiplied storage.
     * @param buffer Source storage borrowed for the call.
     * @return Newly allocated image.
     */
    [[nodiscard]] static std::unique_ptr<Image> FromPixels(PixelBuffer buffer);

    /**
     * @brief Copies this image to a same-sized strided buffer.
     * @param buffer Destination pixels. Row padding remains untouched.
     */
    void CopyTo(PixelBuffer buffer) const;

    /**
     * @brief Encodes this image as lossless PNG.
     * @return Complete encoded file bytes.
     */
    [[nodiscard]] std::vector<std::uint8_t> EncodePng() const;

#if defined(XOS_PICASSO_HAS_FILE_IO)
    /**
     * @brief Writes a lossless PNG file to a platform-native path.
     * @param path Destination filename, replaced if it already exists.
     * @throws std::runtime_error If the file cannot be written.
     */
    void SavePng(const std::filesystem::path& path) const;
#endif

#if defined(XOS_PICASSO_HAS_IMAGE_LOAD)
    /**
     * @brief Decodes a supported image directly from memory.
     * @param bytes Complete encoded image data.
     * @return Owned image in native premultiplied format.
     */
    [[nodiscard]] static std::unique_ptr<Image> Decode(std::span<const std::uint8_t> bytes);

#if defined(XOS_PICASSO_HAS_FILE_IO)
    /**
     * @brief Loads a supported image file using a platform-native path.
     * @param path File to decode.
     * @return Owned image in native premultiplied format.
     */
    [[nodiscard]] static std::unique_ptr<Image> Load(const std::filesystem::path& path);
#endif
#endif

    /**
     * @brief Keeps pixel storage anchored for consumers borrowing the buffer.
     * @param other Existing image.
     */
    Image(const Image& other) = delete;

    /**
     * @brief Prevents replacement of borrowed pixel storage.
     * @param other Existing image.
     * @return The current image.
     */
    Image& operator=(const Image& other) = delete;

    /**
     * @brief Reads the row width.
     * @return Width in pixels.
     */
    [[nodiscard]] int Width() const noexcept;

    /**
     * @brief Reads the row count.
     * @return Height in pixels.
     */
    [[nodiscard]] int Height() const noexcept;

    /**
     * @brief Reads the physical byte stride, including padding on mapped rasters.
     * @return Distance in bytes between raster row starts.
     */
    [[nodiscard]] std::size_t RowBytes() const noexcept;

    /**
     * @brief Reads the physical stride used to index native words.
     * @return Word distance between adjacent rows, including any padding.
     */
    [[nodiscard]] std::size_t StridePixels() const noexcept {
        return stride_words_;
    }

    /**
     * @brief Enables generation-based filter reuse without comparing pixel contents.
     * @details Mutable Row() and Pixels() access invalidate the generation automatically.
     * After a write through a previously retained span or external mapping, call
     * NotifyPixelsChanged() before the next filter. Synchronize all writes with readers.
     */
    void UsePixelNotifications() noexcept;

    /**
     * @brief Invalidates the tracked generation after writes through previously borrowed pixels.
     */
    void NotifyPixelsChanged() noexcept {
        if (pixel_generation_ && ++pixel_generation_ == 0) {
            verified_blur_.reset();
            pixel_generation_ = 1;
        }
    }

    /**
     * @brief Releases retained filter pixels and sets the new maximum pixel payload.
     * @param bytes Maximum bytes per image, or zero to disable caching.
     */
    void SetFilterCacheBudget(std::size_t bytes) noexcept;

    /**
     * @brief Gets the visible words of a native row without its padding.
     * @param y Row index from zero to Height()-1.
     * @return Mutable pixels borrowed until image destruction.
     */
    [[nodiscard]] std::span<std::uint32_t> Row(int y) noexcept {
        NotifyPixelsChanged();
        return storage_.subspan(static_cast<std::size_t>(y) * stride_words_, width_);
    }

    /**
     * @brief Gets the visible words of a read-only native row.
     * @param y Row index from zero to Height()-1.
     * @return Pixels in this row, excluding padding.
     */
    [[nodiscard]] std::span<const std::uint32_t> Row(int y) const noexcept {
        return storage_.subspan(static_cast<std::size_t>(y) * stride_words_, width_);
    }

    /**
     * @brief Copies visible pixels into an equal-sized native image, allowing overlap.
     * @param destination Destination with its own stride.
     */
    void CopyTo(Image& destination) const;

    /**
     * @brief Reports the observed pixel storage base alignment.
     * @return Power-of-two byte alignment up to 64, or zero for empty storage.
     */
    [[nodiscard]] std::size_t Alignment() const noexcept;

    /**
     * @brief Reports the alignment guaranteed by every row's address.
     * @return Power-of-two byte alignment up to 64, or zero for empty storage.
     */
    [[nodiscard]] std::size_t RowAlignment() const noexcept;

    /**
     * @brief Borrows the contiguous pixel storage.
     * @return Mutable storage including inter-row padding. Index rows with StridePixels().
     */
    [[nodiscard]] std::span<std::uint32_t> Pixels() noexcept;

    /**
     * @brief Borrows the contiguous pixel storage.
     * @return Read-only storage including inter-row padding. Index rows with StridePixels().
     */
    [[nodiscard]] std::span<const std::uint32_t> Pixels() const noexcept;

private:

    friend class Canvas;
    friend class Platform;
    friend class GaussianBlur;

    /**
     * @brief Describe the logical extent of a private device attachment without host pixels.
     * @param width Validated device width or zero for a discarded layer.
     * @param height Validated device height or zero for a discarded layer.
     * @param storage Explicit absence of CPU pixel storage.
     * @details Only Canvas may construct this descriptor. It never escapes through Target.
     */
    Image(int width, int height, [[maybe_unused]] std::nullopt_t storage) noexcept
        : width_(width),
          height_(height),
          stride_words_(static_cast<std::size_t>(width)),
          filter_cache_bytes_(0) {
    }

    /**
     * @brief Transfers a stable, disjoint filter result into an equal-sized raster.
     * @param destination Writable target with independent pixel storage.
     */
    void CopyFilterResultTo(Image& destination) const;

    /**
     * @brief Wraps tightly packed native image memory without retaining ownership.
     * @param width Image width in pixels.
     * @param height Image height in pixels.
     * @param storage Memory that outlives the image.
     */
    Image(int width, int height, std::span<std::uint32_t> storage);

    /**
     * @brief Wraps a validated mapped native raster with optional row padding.
     * @param width Visible columns.
     * @param height Visible rows.
     * @param storage Native words available through the final visible pixel.
     * @param stride Physical distance between row starts in words.
     */
    Image(int width, int height, std::span<std::uint32_t> storage, std::size_t stride);

    /**
     * @brief Raster width in pixels.
     */
    int width_;

    /**
     * @brief Raster height in pixels.
     */
    int height_;

    /**
     * @brief Distance in native words between adjacent row starts.
     */
    std::size_t stride_words_;

    /**
     * @brief Owned storage with extra trailing words for base alignment.
     */
    std::vector<std::uint32_t> pixels_;

    /**
     * @brief View of active owned or borrowed storage in raster order.
     */
    std::span<std::uint32_t> storage_;

    /**
     * @brief Maximum combined source and result pixel payload for repeated filters.
     */
    std::size_t filter_cache_bytes_ = 8 * 1024 * 1024;

    /**
     * @brief Counts cached page transfers between optional mapping probes.
     */
    unsigned filter_page_probes_ = 0;

    /**
     * @brief One-based index of a sparsely edited private page, or zero without a hint.
     */
    std::size_t filter_write_page_ = 0;

    /**
     * @brief Nonblocking admission and lookup guard for concurrent read-only filtering.
     */
    mutable std::atomic_flag filtering_ = ATOMIC_FLAG_INIT;

    /**
     * @brief Version of explicitly tracked storage. Zero selects full content verification.
     */
    std::uint64_t pixel_generation_ = 0;

    /**
     * @brief Last observed pixel generation or sampled signature for cache admission.
     */
    mutable std::uint64_t filter_hint_ = 0;

    /**
     * @brief Optional reference input and output for a single verified blur result.
     */
    mutable std::shared_ptr<Detail::VerifiedBlur> verified_blur_;
};

}

#endif
