/**
 * @file appkit-raster-renderer.mm
 * @brief Reuses AppKit CPU frame storage without modifying retained native images.
 */

#include "appkit-raster-renderer.h"

#include "appkit-raster-image.h"

#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"

#include <cstdlib>

namespace XOS::UI::Detail {

/**
 * @brief Give Skia its own reference to the acquired pixel storage.
 * @param metrics Current drawable dimensions.
 * @return Writable CPU surface or an empty result.
 */
sk_sp<SkSurface> AppKitRasterRenderer::Acquire(WindowMetrics metrics) {
    const auto info = SkImageInfo::Make(
        metrics.pixel_width_,
        metrics.pixel_height_,
        kBGRA_8888_SkColorType,
        kOpaque_SkAlphaType,
        SkColorSpace::MakeSRGB());
    const auto rowBytes = info.minRowBytes();
    const auto bytes    = info.computeByteSize(rowBytes);
    if (info.isEmpty() || rowBytes == 0 || bytes == 0 || SkImageInfo::ByteSizeOverflowed(bytes)) {
        return {};
    }
    auto data = AcquirePixels(bytes);
    if (!data) {
        return {};
    }
    auto surface = SkSurfaces::WrapPixels(
        info,
        data->writable_data(),
        rowBytes,
        [](void*, void* context) { static_cast<SkData*>(context)->unref(); },
        data.get());
    if (surface) {
        frame_ = data;
        static_cast<void>(data.release());
    }
    return surface;
}

/**
 * @brief Build a native image that retains the pixel buffer independently of the window.
 * @param pixels View of the current CPU surface.
 * @return Retained Core Graphics image.
 */
CGImageRef AppKitRasterRenderer::MakeImage(const SkPixmap& pixels) const {
    if (!frame_ || pixels.addr() != frame_->data()) {
        return nullptr;
    }
    const auto raster = SkImages::RasterFromData(pixels.info(), frame_, pixels.rowBytes());
    return raster ? CreateAppKitRasterImage(*raster, true) : nullptr;
}

/**
 * @brief Retire the frame reference after presentation or an aborted paint.
 */
void AppKitRasterRenderer::Finish() noexcept {
    frame_.reset();
}

/**
 * @brief Choose a free buffer and retire storage after a large change in drawable size.
 * @param bytes Required capacity for the new drawable.
 * @return Retained backing pixels, or empty on allocation failure.
 */
sk_sp<SkData> AppKitRasterRenderer::AcquirePixels(std::size_t bytes) {
    constexpr std::size_t kPoolBytes = 32 * 1024 * 1024;
    sk_sp<SkData>*        reusable   = nullptr;
    sk_sp<SkData>*        replace    = nullptr;
    std::size_t           cached     = 0;
    for (auto& buffer : pool_) {
        if (buffer &&
            (bytes > kPoolBytes || buffer->size() / 2 > bytes || bytes / 2 > buffer->size())) {
            buffer.reset();
        }
        if (buffer) {
            cached += buffer->size();
        }
        // A native consumer can release on another thread. Once the pool is the sole
        // owner, only this UI thread can publish the buffer again.
        if (buffer && !buffer->unique()) {
            continue;
        }
        if (buffer && buffer->size() >= bytes) {
            if (!reusable || buffer->size() < (*reusable)->size()) {
                reusable = &buffer;
            }
        } else if (!replace || !buffer) {
            replace = &buffer;
        }
    }
    if (reusable) {
        return *reusable;
    }

    // Nearby window sizes share an allocation capacity while the actual image and
    // row stride still match the drawable exactly.
    constexpr std::size_t kCapacityStep = 1 << 20;
    std::size_t           capacity      = bytes;
    bool                  cache         = false;
    if (replace && bytes <= kPoolBytes) {
        const auto rounded   = bytes < kCapacityStep
                                   ? bytes
                                   : (bytes + kCapacityStep - 1) / kCapacityStep * kCapacityStep;
        const auto available = kPoolBytes - cached + (*replace ? (*replace)->size() : 0);
        if (rounded <= available) {
            capacity = rounded;
            cache    = true;
        }
    }
    const auto pixels = std::malloc(capacity);
    if (!pixels) {
        return {};
    }
    auto data = SkData::MakeWithProc(
        pixels,
        capacity,
        [](const void* address, void*) { std::free(const_cast<void*>(address)); },
        nullptr);
    if (cache) {
        *replace = data;
    }
    return data;
}

}
