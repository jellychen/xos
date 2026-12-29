/**
 * @file appkit-raster-renderer.mm
 * @brief Reuses AppKit CPU frame storage without modifying retained native images.
 */

#include "appkit-raster-renderer.h"

#include "appkit-raster-image.h"
#include "common/memory/virtual-memory.h"

#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Give the frame reader ownership of pages that bypass the malloc large-block cache.
 * @param capacity Logical byte length of the raster backing.
 * @return Shared backing data or empty when allocation fails.
 */
sk_sp<SkData> AllocateMappedPixels(std::size_t capacity) {
    auto allocation = Common::VirtualMemory::Allocate(capacity);
    if (!allocation) {
        return {};
    }
    auto owner = std::make_unique<Common::VirtualMemory>(std::move(allocation).GetValue());
    auto data  = SkData::MakeWithProc(
        owner->Bytes().data(),
        capacity,
        [](const void*, void* storage) { delete static_cast<Common::VirtualMemory*>(storage); },
        owner.get());
    if (data) {
        static_cast<void>(owner.release());
    }
    return data;
}
}

/**
 * @brief Give Skia its own reference to the acquired pixel storage.
 * @param metrics Current drawable dimensions.
 * @param opaque True when Skia can treat the frame as opaque.
 * @return Writable CPU surface or an empty result.
 */
sk_sp<SkSurface> AppKitRasterRenderer::Acquire(WindowMetrics metrics, bool opaque) {
    const auto info = SkImageInfo::Make(
        metrics.pixel_width_,
        metrics.pixel_height_,
        kBGRA_8888_SkColorType,
        opaque ? kOpaque_SkAlphaType : kPremul_SkAlphaType,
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
    return raster ? CreateAppKitRasterImage(*raster, pixels.isOpaque()) : nullptr;
}

/**
 * @brief Retire the frame reference after presentation or an aborted paint.
 */
void AppKitRasterRenderer::Finish() noexcept {
    frame_.reset();
}

/**
 * @brief Avoid retaining a second pool once the window has switched to shared presentation.
 */
void AppKitRasterRenderer::ReleaseCachedBuffers() noexcept {
    pool_ = {};
}

/**
 * @brief Choose a free buffer and retire storage after a large change in drawable size.
 * @param bytes Required capacity for the new drawable.
 * @return Retained backing pixels, or empty on allocation failure.
 */
sk_sp<SkData> AppKitRasterRenderer::AcquirePixels(std::size_t bytes) {
    constexpr std::size_t kRasterPoolBytes  = 32 * 1024 * 1024;
    constexpr std::size_t kMappedFrameBytes = 64 * 1024 * 1024;
    constexpr std::size_t kMappedPoolBytes  = 2 * kMappedFrameBytes;
    const bool            mapped            = bytes > kRasterPoolBytes;
    const auto            poolBytes         = mapped ? kMappedPoolBytes : kRasterPoolBytes;
    const auto            cacheable         = bytes <= kMappedFrameBytes;
    sk_sp<SkData>*        reusable          = nullptr;
    sk_sp<SkData>*        replace           = nullptr;
    std::size_t           cached            = 0;
    for (auto& buffer : pool_) {
        if (buffer) {
            const auto capacity = buffer->size();
            const auto smaller  = std::min(bytes, capacity);
            const auto larger   = std::max(bytes, capacity);

            /*
             * Drop old mapped buffers on a substantial shrink, even if native images retain them.
             */
            const auto tolerance = mapped ? smaller / 4 : smaller;
            if (!cacheable || mapped != (capacity > kRasterPoolBytes) ||
                larger - smaller > tolerance) {
                buffer.reset();
            } else {
                cached += capacity;
            }
        }

        /*
         * A native consumer can release on another thread. Once the pool is the sole
         * owner, only this UI thread can publish the buffer again.
         */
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

    /*
     * Nearby window sizes share an allocation capacity while the actual image and
     * row stride still match the drawable exactly.
     */
    constexpr std::size_t kCapacityStep = 1 << 20;
    std::size_t           capacity      = bytes;
    bool                  cache         = false;
    if (replace && cacheable) {
        const auto rounded   = bytes < kCapacityStep
                                   ? bytes
                                   : (bytes + kCapacityStep - 1) / kCapacityStep * kCapacityStep;
        const auto available = poolBytes - cached + (*replace ? (*replace)->size() : 0);
        if (rounded <= available) {
            capacity = rounded;
            cache    = true;
        }
    }
    auto data = mapped ? AllocateMappedPixels(capacity) : nullptr;
    if (!data) {
        const auto pixels = std::malloc(capacity);
        if (!pixels) {
            return {};
        }
        data = SkData::MakeWithProc(
            pixels,
            capacity,
            [](const void* address, void*) { std::free(const_cast<void*>(address)); },
            nullptr);
    }
    if (cache) {
        *replace = data;
    }
    return data;
}
}
