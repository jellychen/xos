/**
 * @file image.cc
 * @brief Owned CPU image storage and validated dimensions.
 */

#include "image.h"
#include "../core/failure.h"

#include "pixel-import.h"

#if defined(XOS_PICASSO_RASTER_PAGE_COPY)
#include "../platform/apple/raster-pages.h"
#endif

#include <algorithm>
#include <bit>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace XOS::Picasso {

namespace {

/**
 * @brief Minimum raster base alignment in bytes.
 */
constexpr std::size_t kRasterAlignment = 64;

/**
 * @brief Gets the byte alignment required by enabled transfer backends.
 * @param count Number of visible words.
 * @return Power-of-two alignment, at least 64 bytes.
 */
std::size_t StorageAlignment([[maybe_unused]] std::size_t count) noexcept {
#if defined(XOS_PICASSO_RASTER_PAGE_COPY)
    return Detail::RasterPageAlignment(count);
#else
    return kRasterAlignment;
#endif
}

/**
 * @brief Computes a checked pixel count.
 * @param width Pixel width.
 * @param height Pixel height.
 * @return Count that fits the address space and an int-sized byte stride.
 * @throws std::length_error If dimensions exceed those bounds.
 */
std::size_t PixelCount(int width, int height) {
    const auto maxPixels = std::vector<std::uint32_t>().max_size();
    if (width < 0 || height < 0 ||
        width > std::numeric_limits<int>::max() / static_cast<int>(sizeof(std::uint32_t)) ||
        (width != 0 && static_cast<std::size_t>(height) > maxPixels / width)) {
        Detail::Fail<std::length_error>("Picasso image dimensions out of range");
    }
    return static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
}

/**
 * @brief Counts safe native storage plus space for aligning its base pointer.
 * @param width Pixel width.
 * @param height Pixel height.
 * @return Number of words to allocate including alignment room.
 */
std::size_t AlignedStorageCount(int width, int height) {
    const auto count        = PixelCount(width, height);
    const auto paddingWords = StorageAlignment(count) / sizeof(std::uint32_t) - 1;
    if (count > std::vector<std::uint32_t>().max_size() - paddingWords) {
        Detail::Fail<std::length_error>("Picasso aligned image dimensions out of range");
    }
    return count == 0 ? 0 : count + paddingWords;
}

}

/**
 * @brief Starts generation tracking and releases any contents retained for byte verification.
 */
void Image::UsePixelNotifications() noexcept {
    if (!pixel_generation_) {
        verified_blur_.reset();
        filter_hint_      = 0;
        pixel_generation_ = 1;
    }
}

/**
 * @brief Changes this image's filter budget and immediately releases its retained result.
 * @param bytes Maximum combined source and output pixel bytes.
 */
void Image::SetFilterCacheBudget(std::size_t bytes) noexcept {
    verified_blur_.reset();
    filter_hint_        = 0;
    filter_cache_bytes_ = bytes;
}

/**
 * @brief Allocates one zero-initialized word per pixel.
 * @param width Row width in pixels.
 * @param height Row count.
 * @param filterCacheBytes Byte budget for retained filter pixels on this image.
 */
Image::Image(int width, int height, std::size_t filterCacheBytes)
    : width_(width),
      height_(height),
      stride_words_(static_cast<std::size_t>(width)),
      pixels_(AlignedStorageCount(width, height)),
      filter_cache_bytes_(filterCacheBytes) {
    if (!pixels_.empty()) {
        /*
         * Overallocate ordinary words and align the active span. This retains
         * real pixel objects without requiring a platform aligned-allocation API.
         */
        const auto  count     = stride_words_ * static_cast<std::size_t>(height_);
        const auto  alignment = StorageAlignment(count);
        void*       base      = pixels_.data();
        std::size_t bytes     = pixels_.size() * sizeof(std::uint32_t);
        void*       aligned   = std::align(alignment, count * sizeof(std::uint32_t), base, bytes);
        storage_              = {static_cast<std::uint32_t*>(aligned), count};
    }
}

/**
 * @brief Retains a checked reference to caller-owned pixel memory.
 * @param width Image width.
 * @param height Image height.
 * @param storage Tightly packed writable pixels.
 */
Image::Image(int width, int height, std::span<std::uint32_t> storage)
    : width_(width),
      height_(height),
      stride_words_(static_cast<std::size_t>(width)),
      storage_(storage) {
    if (storage.size() != PixelCount(width, height)) {
        Detail::Fail<std::invalid_argument>(
            "Picasso native pixel count does not match image dimensions");
    }
}

/**
 * @brief Checks the rounded row layout before a native buffer is exposed to raster operations.
 * @param width Visible image width.
 * @param height Visible image height.
 * @param storage Memory range borrowed from the native surface.
 * @param stride Word distance between rows.
 */
Image::Image(int width, int height, std::span<std::uint32_t> storage, std::size_t stride)
    : width_(width), height_(height), stride_words_(stride), storage_(storage) {
    const auto count = PixelCount(width, height);
    if (!count || stride < static_cast<std::size_t>(width) || stride > storage.size() / height) {
        Detail::Fail<std::invalid_argument>("Picasso mapped raster stride or dimensions invalid");
    }
    storage_ = storage.first(stride * static_cast<std::size_t>(height));
}

/**
 * @brief Validates the input length before allocating and converting packed RGBA pixels.
 * @param width Pixel width.
 * @param height Pixel height.
 * @param rgba Tightly packed straight-alpha source.
 * @return Newly allocated premultiplied image.
 */
std::unique_ptr<Image> Image::FromRgba(int width, int height, std::span<const std::uint8_t> rgba) {
    const auto count = PixelCount(width, height);
    if (rgba.size() % 4 != 0 || rgba.size() / 4 != count) {
        Detail::Fail<std::invalid_argument>(
            "Picasso RGBA byte count does not match image dimensions");
    }
    auto image = std::make_unique<Image>(width, height);
    Detail::ImportRgba(rgba, image->Pixels());
    return image;
}

/**
 * @brief Returns the stored width.
 * @return Number of pixels per row.
 */
int Image::Width() const noexcept {
    return width_;
}

/**
 * @brief Returns the stored height.
 * @return Number of rows.
 */
int Image::Height() const noexcept {
    return height_;
}

/**
 * @brief Computes the byte length of one native raster row.
 * @return Tightly packed native stride.
 */
std::size_t Image::RowBytes() const noexcept {
    return stride_words_ * sizeof(std::uint32_t);
}

/**
 * @brief Determines base alignment for owned or borrowed native pixels.
 * @return Power-of-two alignment up to the owned storage guarantee.
 */
std::size_t Image::Alignment() const noexcept {
    if (storage_.empty()) {
        return 0;
    }
    const auto    address = reinterpret_cast<std::uintptr_t>(storage_.data());
    constexpr int kBits   = std::countr_zero(kRasterAlignment);
    return std::size_t{1} << std::min(kBits, std::countr_zero(address));
}

/**
 * @brief Computes the largest shared alignment of all row starts.
 * @return Row alignment, or zero for an empty image.
 */
std::size_t Image::RowAlignment() const noexcept {
    const auto base = Alignment();
    return height_ <= 1 || base == 0 ? base : std::gcd(base, RowBytes());
}

/**
 * @brief Provides mutable access for software presentation and interoperable surfaces.
 * @return A borrow of all pixels.
 */
std::span<std::uint32_t> Image::Pixels() noexcept {
    NotifyPixelsChanged();
    return storage_;
}

/**
 * @brief Transfers a cached raster, preserving external mappings and all borrowed addresses.
 * @param destination Independent image of equal dimensions.
 */
void Image::CopyFilterResultTo(Image& destination) const {
    if (this == &destination) {
        return;
    }
#if defined(XOS_PICASSO_RASTER_PAGE_COPY)
    if (!pixels_.empty() && !destination.pixels_.empty() &&
        Detail::CopyRasterPages(
            storage_,
            destination.storage_,
            destination.filter_page_probes_,
            destination.filter_write_page_)) {
        destination.NotifyPixelsChanged();
        return;
    }
#endif
    CopyTo(destination);
}

/**
 * @brief Provides read-only access to the raster.
 * @return A borrow of all pixels.
 */
std::span<const std::uint32_t> Image::Pixels() const noexcept {
    return storage_;
}

}
