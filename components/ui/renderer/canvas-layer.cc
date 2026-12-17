/**
 * @file canvas-layer.cc
 * @brief Creates and composites offscreen surfaces without crossing rendering devices.
 */

#include "canvas-layer.h"

#include "paint-device-transform.h"

#include "include/core/SkColorSpace.h"

#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Allocate on the scene's device or keep existing pixels when it still matches.
 * @param drawing Scene canvas receiving the logical draw.
 * @param bounds Local logical bounds.
 * @return Whether the layer is retained, newly created or unavailable.
 */
CanvasLayer::Status CanvasLayer::Prepare(SkCanvas& drawing, const SkRect& bounds) {
    const auto metrics = CanvasMetrics::Resolve(
        SkSize::Make(bounds.width(), bounds.height()), PaintDeviceTransform::Get(drawing));
    auto&       canvas  = PaintDeviceTransform::GetTarget(drawing);
    const auto* context = GrAsDirectContext(canvas.recordingContext());
    const auto  device  = context ? context->directContextID() : GrDirectContext::DirectContextID{};
    const auto  target  = canvas.imageInfo();
    auto        type    = target.colorType();
#if !defined(XOS_UI_APPKIT)
    if (context && context->backend() == GrBackendApi::kDirect3D) {
        type = kRGBA_8888_SkColorType;
    }
#endif
    if (type != kBGRA_8888_SkColorType && type != kRGBA_8888_SkColorType) {
        type = kN32_SkColorType;
    }
    if (surface_ && metrics_.logical_size_ == metrics.logical_size_ &&
        metrics_.pixel_ratio_ == metrics.pixel_ratio_ && device_ == device &&
        surface_->imageInfo().colorType() == type &&
        SkColorSpace::Equals(surface_->imageInfo().colorSpace(), target.colorSpace())) {
        return Status::RETAINED;
    }
    Reset();
    if (metrics.physical_size_.isEmpty()) {
        return Status::UNAVAILABLE;
    }
    const auto info = SkImageInfo::Make(
        metrics.physical_size_.width(),
        metrics.physical_size_.height(),
        type,
        kPremul_SkAlphaType,
        target.refColorSpace());
    auto next = canvas.makeSurface(info);
    if (!next && !canvas.recordingContext()) {
        next = SkSurfaces::Raster(info);
    }
    if (!next || next->recordingContext() != canvas.recordingContext()) {
        return Status::UNAVAILABLE;
    }
    surface_ = std::move(next);
    metrics_ = metrics;
    device_  = device;
    return Status::CREATED;
}

/**
 * @brief Let Skia reuse storage once this layer releases its previous snapshot.
 * @return Surface canvas that uses physical pixels before the caller scales it.
 */
SkCanvas& CanvasLayer::BeginUpdate() noexcept {
    image_.reset();
    return *surface_->getCanvas();
}

/**
 * @brief Read the geometry of the current backing surface.
 * @return Borrowed logical and physical metrics.
 */
const CanvasMetrics& CanvasLayer::GetMetrics() const noexcept {
    return metrics_;
}

/**
 * @brief Composite current pixels without rasterizing or reading back the backing surface.
 * @param drawing Scene destination.
 * @param bounds Logical viewport.
 */
void CanvasLayer::Paint(SkCanvas& drawing, const SkRect& bounds) {
    if (!image_ && surface_) {
        image_ = surface_->makeImageSnapshot();
        if (device_.isValid()) {
            CanvasLayerBatch::DidUpdate(surface_->recordingContext());
        }
    }
    if (image_) {
        const auto ratio = metrics_.pixel_ratio_;
        const auto source =
            SkRect::MakeWH(bounds.width() * ratio.width(), bounds.height() * ratio.height());
        drawing.drawImageRect(
            image_,
            source,
            bounds,
            SkSamplingOptions(SkFilterMode::kLinear),
            nullptr,
            SkCanvas::kStrict_SrcRectConstraint);
    }
}

/**
 * @brief Drop this layer's references to device resources.
 */
void CanvasLayer::Reset() noexcept {
    image_.reset();
    surface_.reset();
}

}
