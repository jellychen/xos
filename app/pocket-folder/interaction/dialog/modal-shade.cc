/**
 * @file modal-shade.cc
 * @brief Bound the cost of blurring a large inactive desktop surface.
 */

#include "modal-shade.h"
#include <include/core/SkBitmap.h>
#include <include/core/SkCanvas.h>
#include <include/core/SkImage.h>
#include <include/core/SkSurface.h>
#include <include/effects/SkImageFilters.h>
#include <cmath>

namespace XOS::PocketFolder {

namespace {
/**
 * @brief Translucent cool tint shared by blurred and fallback backdrops.
 */
constexpr SkColor kScrim = 0x9905080f;

/**
 * @brief Filter a reduced copy of the raster. Avoid reading accelerated surfaces back to the CPU.
 * @param canvas Destination before painting the modal overlay.
 * @param bounds Full logical window rectangle.
 * @return Filtered image or null when only tinting is possible.
 */
sk_sp<SkImage> Frost(SkCanvas& canvas, const SkRect& bounds) {
    SkPixmap source;
    if (!canvas.peekPixels(&source) || source.width() < 1 || source.height() < 1 ||
        canvas.getTotalMatrix().mapRect(bounds).round() != source.bounds()) {
        return {};
    }

    // Two points per sample keep the effective blur near three logical points on both scales.
    const auto width  = static_cast<int>(std::ceil(bounds.width() / 2));
    const auto height = static_cast<int>(std::ceil(bounds.height() / 2));
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096) {
        return {};
    }
    const auto info = source.info().makeWH(width, height);
    SkBitmap   reduced;
    if (!reduced.tryAllocPixels(info) ||
        !source.scalePixels(reduced.pixmap(), SkSamplingOptions(SkFilterMode::kLinear))) {
        return {};
    }
    reduced.setImmutable();
    const auto image  = SkImages::RasterFromBitmap(reduced);
    auto       target = SkSurfaces::Raster(info);
    if (!target || !image) {
        return {};
    }
    SkPaint filter;
    filter.setBlendMode(SkBlendMode::kSrc);
    filter.setImageFilter(SkImageFilters::Blur(1.5f, 1.5f, SkTileMode::kClamp, nullptr));
    target->getCanvas()->drawImage(image, 0, 0, SkSamplingOptions(), &filter);
    // Composite the tint on the small surface before the single full-window copy.
    target->getCanvas()->drawColor(kScrim);
    return target->makeImageSnapshot();
}
}

/**
 * @brief Apply the inactive tint even when the backing pixels cannot be sampled.
 * @param canvas Parent surface before its modal child is composited.
 * @param bounds Full client area.
 */
void ModalShade::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (auto image = Frost(canvas, bounds)) {
        SkPaint copy;
        copy.setBlendMode(SkBlendMode::kSrc);
        canvas.drawImageRect(image, bounds, SkSamplingOptions(SkFilterMode::kLinear), &copy);
    } else {
        canvas.drawColor(kScrim);
    }
}

}  // namespace XOS::PocketFolder
