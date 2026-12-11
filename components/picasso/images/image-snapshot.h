/**
 * @file image-snapshot.h
 * @brief Immutable native pixels for repeated filtering and drawing.
 */

#ifndef XOS_PICASSO_IMAGES_IMAGE_SNAPSHOT_H
#define XOS_PICASSO_IMAGES_IMAGE_SNAPSHOT_H

#include "image.h"

#include <atomic>
#include <utility>

namespace XOS::Picasso {
namespace Detail {
struct CachedBlur;
}

/**
 * @brief Owns a packed copy of the visible pixels, independent of subsequent source edits.
 * @details Concurrent readers may share a snapshot. Creating one requires exclusive access
 * to the source against writers, just like copying an Image.
 */
class ImageSnapshot {
public:

    /**
     * @brief Captures a source once and sets the maximum pixel bytes retained for filtered output.
     * @param source Native raster, optionally padded or externally owned.
     * @param filterCacheBytes Limit for one retained blur result. Zero disables retention.
     */
    explicit ImageSnapshot(const Image& source, std::size_t filterCacheBytes = 4 * 1024 * 1024)
        : ImageSnapshot(
              std::make_unique<Image>(source.Width(), source.Height(), 0),
              filterCacheBytes) {
        source.CopyTo(*raster_);
    }

    /**
     * @brief Imports an external layout directly into immutable native pixels.
     * @param pixels Visible input pixels and stride, borrowed for the call.
     * @param filterCacheBytes Maximum retained result pixel bytes.
     * @return Independent immutable resource with no intermediate native raster copy.
     */
    [[nodiscard]] static ImageSnapshot FromPixels(
        PixelBuffer pixels,
        std::size_t filterCacheBytes = 4 * 1024 * 1024) {
        return ImageSnapshot(Image::FromPixels(pixels), filterCacheBytes);
    }

    /**
     * @brief Converts straight RGBA input directly into the owned immutable raster.
     * @param width Visible columns.
     * @param height Visible rows.
     * @param rgba Tightly packed four-byte straight-alpha pixels.
     * @param filterCacheBytes Maximum retained result pixel bytes.
     * @return Immutable premultiplied pixels.
     */
    [[nodiscard]] static ImageSnapshot FromRgba(
        int                           width,
        int                           height,
        std::span<const std::uint8_t> rgba,
        std::size_t                   filterCacheBytes = 4 * 1024 * 1024) {
        return ImageSnapshot(Image::FromRgba(width, height, rgba), filterCacheBytes);
    }

#if defined(XOS_PICASSO_HAS_IMAGE_LOAD)
    /**
     * @brief Decodes compressed bytes directly into a private immutable native raster.
     * @param bytes Complete encoded image.
     * @param filterCacheBytes Maximum retained result pixel bytes.
     * @return Snapshot owning the decoder output.
     */
    [[nodiscard]] static ImageSnapshot Decode(
        std::span<const std::uint8_t> bytes,
        std::size_t                   filterCacheBytes = 4 * 1024 * 1024) {
        return ImageSnapshot(Image::Decode(bytes), filterCacheBytes);
    }

#if defined(XOS_PICASSO_HAS_FILE_IO)
    /**
     * @brief Loads a compressed image from disk as an immutable rendering resource.
     * @param path Platform-native file path.
     * @param filterCacheBytes Maximum retained result pixel bytes.
     * @return Snapshot owning the decoder output.
     */
    [[nodiscard]] static ImageSnapshot Load(
        const std::filesystem::path& path,
        std::size_t                  filterCacheBytes = 4 * 1024 * 1024) {
        return ImageSnapshot(Image::Load(path), filterCacheBytes);
    }
#endif
#endif

    /**
     * @brief Borrows the captured pixels for painting or sampling.
     * @return Read-only raster valid for this snapshot's lifetime.
     */
    [[nodiscard]] const Image& Raster() const noexcept {
        return *raster_;
    }

    /**
     * @brief Retains immutable raster storage for deferred drawing.
     * @return Shared pixels independent of the snapshot's lifetime.
     */
    [[nodiscard]] std::shared_ptr<const Image> ShareRaster() const noexcept {
        return raster_;
    }

private:

    friend class GaussianBlur;

    /**
     * @brief Takes exclusive ownership of a newly created raster that has no writable aliases.
     * @param raster Private image supplied by a factory.
     * @param filterCacheBytes Maximum retained result bytes.
     */
    ImageSnapshot(std::unique_ptr<Image> raster, std::size_t filterCacheBytes)
        : raster_(std::move(raster)), filter_cache_bytes_(filterCacheBytes) {
        raster_->SetFilterCacheBudget(0);
    }

    /**
     * @brief Private packed raster owned for the full snapshot lifetime.
     */
    std::shared_ptr<Image> raster_;

    /**
     * @brief Maximum filtered pixel payload retained by this instance.
     */
    std::size_t filter_cache_bytes_;

    /**
     * @brief Guards lookup and publication without requiring a thread runtime.
     */
    mutable std::atomic_flag filtering_ = ATOMIC_FLAG_INIT;

    /**
     * @brief Most recently published filter settings and output, protected by filtering_.
     */
    mutable std::shared_ptr<const Detail::CachedBlur> blurred_;
};

}

#endif
