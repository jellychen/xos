/**
 * @file image.cc
 * @brief Loads and fits Skia raster images.
 */

#include "image.h"

#include "renderer/image-asset.h"
#include "view/layout/fit-rect.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"

#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kObjectFitAttribute[] = "object-fit";
constexpr char kSrcAttribute[]       = "src";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kCover[]   = "cover";
constexpr char kContain[] = "contain";

}

/**
 * @brief Construct an empty asset view.
 */
ImageView::ImageView() : Element(true, false) {
}

/**
 * @brief Dispose of the current Skia asset.
 */
ImageView::~ImageView() = default;

/**
 * @brief Apply properties for this view.
 * @param name Declarative property.
 * @param value Value to parse.
 * @return True if recognized and valid.
 */
bool ImageView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kObjectFitAttribute) {
        if (value != kCover && value != kContain) {
            return false;
        }
        SetCover(value == kCover);
        return true;
    }
    return name == kSrcAttribute ? LoadFile(value) : Element::SetAttribute(name, value);
}

/**
 * @brief Change image fitting without modifying its intrinsic layout size.
 * @param cover True to crop overflow at the current viewport.
 */
void ImageView::SetCover(bool cover) noexcept {
    if (cover_ != cover) {
        cover_ = cover;
        Invalidate();
    }
}

/**
 * @brief Install a raster image and refresh its intrinsic size.
 * @param image Shared image for drawing.
 */
void ImageView::SetImage(sk_sp<SkImage> image) {
    if (image_ != image) {
        image_ = std::move(image);
        InvalidateMeasurement();
    }
}

/**
 * @brief Decode a local raster file through Skia.
 * @param path Local filename.
 * @return True on successful decoding.
 */
bool ImageView::LoadFile(std::string_view path) {
    auto image = Detail::LoadRasterImage(path);
    if (!image) {
        return false;
    }
    SetImage(std::move(image));
    return true;
}

/**
 * @brief Return the asset's natural size.
 * @return Logical width and height.
 */
SkSize ImageView::MeasureContent() const noexcept {
    return image_ ? SkSize::Make(image_->width(), image_->height()) : SkSize::Make(0, 0);
}

/**
 * @brief Compose the asset in the available logical bounds.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Element-local clip.
 */
void ImageView::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (image_) {
        const auto destination = Detail::FitRect(MeasureContent(), bounds, cover_);
        canvas.drawImageRect(image_, destination, SkSamplingOptions(SkFilterMode::kLinear));
    }
}

}
