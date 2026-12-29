/**
 * @file canvas-layer.cc
 * @brief Creates and composites offscreen surfaces without crossing rendering devices.
 */

#include "canvas-layer.h"

#include "paint-device-transform.h"

#include "include/core/SkColorSpace.h"

#include <atomic>
#include <cmath>
#include <utility>

namespace XOS::UI::Detail {
namespace {
/*
 * Count nominal RGBA backing bytes, not driver overhead or snapshots retained by other owners.
 */
constexpr std::size_t kScaledLayerBudget = 64u * 1024 * 1024;
std::atomic_size_t    scaledLayerBytes{0};
}

/**
 * @brief Release the resources retained by the canvas layer instance.
 */
CanvasLayer::~CanvasLayer() {
    Reset();
}

/**
 * @brief Allocate on the scene's device or keep existing pixels when it still matches.
 * @param drawing Scene canvas receiving the logical draw.
 * @param bounds Local logical bounds.
 * @return Whether the layer is retained, newly created or unavailable.
 */
CanvasLayer::Status CanvasLayer::Prepare(SkCanvas& drawing, const SkRect& bounds) {
    return PrepareMetrics(
        drawing,
        CanvasMetrics::Resolve(
            SkSize::Make(bounds.width(), bounds.height()), PaintDeviceTransform::Get(drawing)));
}

/**
 * @brief Match immutable vector content to a reusable resolution within the shared byte budget.
 * @param drawing Drawing.
 * @param logicalSize Logical size.
 * @return Status of the backing at the requested scale.
 */
CanvasLayer::Status CanvasLayer::PrepareScaled(SkCanvas& drawing, SkSize logicalSize) {
    /*
     * Hysteresis keeps a drag across a density boundary from rebuilding the texture every frame.
     */
    const auto matrix    = PaintDeviceTransform::Get(drawing);
    const auto requested = matrix.getMaxScale();
    if (!(requested > 0) || !std::isfinite(requested) || matrix.hasPerspective()) {
        Reset();
        return Status::UNAVAILABLE;
    }
    const auto  previous = metrics_.pixel_ratio_.width();
    const float density  = surface_ && previous >= requested && previous < requested * 2.f
                               ? previous
                               : std::ceil(requested * 2.f) * .5f;
    const auto  metrics  = CanvasMetrics::Resolve(logicalSize, SkMatrix::Scale(density, density));
    const auto  size     = metrics.physical_size_;
    if (size.isEmpty() || size.width() > 8192 || size.height() > 8192 ||
        size.width() * size.height() > 8 * 1024 * 1024) {
        Reset();
        return Status::UNAVAILABLE;
    }
    return PrepareMetrics(drawing, metrics, 4u * size.width() * size.height());
}

/**
 * @brief Reconcile backing dimensions with the current paint transform.
 * @param drawing Drawing.
 * @param metrics Dimensions and pixel scale of the target.
 * @param bytes Size in bytes.
 * @return Status of the layer backing after the metrics change.
 */
CanvasLayer::Status
CanvasLayer::PrepareMetrics(SkCanvas& drawing, const CanvasMetrics& metrics, std::size_t bytes) {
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
    if (surface_ && bytes == scaled_bytes_ && metrics_.logical_size_ == metrics.logical_size_ &&
        metrics_.pixel_ratio_ == metrics.pixel_ratio_ && device_ == device &&
        surface_->imageInfo().colorType() == type &&
        SkColorSpace::Equals(surface_->imageInfo().colorSpace(), target.colorSpace())) {
        return Status::RETAINED;
    }
    Reset();
    if (metrics.physical_size_.isEmpty()) {
        return Status::UNAVAILABLE;
    }
    if (bytes) {
        auto used = scaledLayerBytes.load(std::memory_order_relaxed);
        do {
            if (used + bytes > kScaledLayerBudget) {
                return Status::UNAVAILABLE;
            }
        } while (
            !scaledLayerBytes.compare_exchange_weak(used, used + bytes, std::memory_order_relaxed));
        scaled_bytes_ = bytes;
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
        Reset();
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
    metrics_ = {};
    image_.reset();
    surface_.reset();
    if (scaled_bytes_) {
        scaledLayerBytes.fetch_sub(std::exchange(scaled_bytes_, 0), std::memory_order_relaxed);
    }
}

}
