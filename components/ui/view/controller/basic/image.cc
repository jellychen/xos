/**
 * @file image.cc
 * @brief Loads and fits Skia raster images.
 */

#include "image.h"

#include "../../../renderer/image-asset.h"
#include "../../../renderer/fit-rect.h"
#include "../../attr/attributes.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkColorFilter.h"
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
    if (name == "object-position") {
        const auto position = Detail::ParsePoint(value);
        return position && SetObjectPosition(*position);
    }
    if (name == "image-tint") {
        if (value == "none") {
            SetColorFilter(nullptr);
            return true;
        }
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        if (tint_ == color) {
            return true;
        }
        SetColorFilter(SkColorFilters::Blend(*color, SkBlendMode::kSrcIn));
        tint_ = color;
        return true;
    }
    if (name == kObjectFitAttribute) {
        if (value == kCover) {
            SetFit(Fit::COVER);
        } else if (value == kContain) {
            SetFit(Fit::CONTAIN);
        } else if (value == "fill") {
            SetFit(Fit::FILL);
        } else if (value == "tile") {
            SetFit(Fit::TILE);
        } else {
            return false;
        }
        return true;
    }
    return name == kSrcAttribute ? LoadFile(value) : Element::SetAttribute(name, value);
}

/**
 * @brief Change image fitting without modifying its intrinsic layout size.
 * @param cover True to crop overflow at the current viewport.
 */
void ImageView::SetCover(bool cover) noexcept {
    SetFit(cover ? Fit::COVER : Fit::CONTAIN);
}

/**
 * @brief Update the fit.
 * @param mode Mode for fit.
 */
void ImageView::SetFit(Fit mode) noexcept {
    if (fit_ != mode) {
        fit_ = mode;
        tile_.reset();
        Invalidate();
    }
}

/**
 * @brief Set the normalized focal position for contain and cover, centered by default.
 * @param position Location within the target.
 * @return True if the change to object position was accepted.
 */
bool ImageView::SetObjectPosition(SkPoint position) noexcept {
    if (!(position.x() >= 0 && position.x() <= 1 && position.y() >= 0 && position.y() <= 1)) {
        return false;
    }
    if (position_ != position) {
        position_ = position;
        Invalidate();
    }
    return true;
}

/**
 * @brief Retain a filter for all image modes, or clear it with nullptr.
 * @param filter Filter for color filter.
 */
void ImageView::SetColorFilter(sk_sp<SkColorFilter> filter) {
    if (filter_ != filter) {
        tint_.reset();
        filter_ = std::move(filter);
        Invalidate();
    }
}

/**
 * @brief Install a raster image and refresh its intrinsic size.
 * @param image Shared image for drawing.
 */
void ImageView::SetImage(sk_sp<SkImage> image) {
    if (image_ != image) {
        const auto before = MeasureContent();
        image_            = std::move(image);
        tile_.reset();
        if (before == MeasureContent()) {
            Invalidate();
        } else {
            InvalidateMeasurement();
        }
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
    if (!image_) {
        return;
    }
    const SkSamplingOptions sampling(SkFilterMode::kLinear);
    if (fit_ == Fit::TILE) {
        if (!tile_) {
            tile_ = image_->makeShader(SkTileMode::kRepeat, SkTileMode::kRepeat, sampling);
        }
        if (!tile_) {
            return;
        }
        SkPaint paint;
        paint.setShader(tile_);
        paint.setColorFilter(filter_);
        canvas.drawRect(bounds, paint);
        return;
    }
    auto destination =
        fit_ == Fit::FILL ? bounds : Detail::FitRect(MeasureContent(), bounds, fit_ == Fit::COVER);
    if (position_ != SkPoint::Make(0.5f, 0.5f)) {
        destination.offset(
            (bounds.width() - destination.width()) * (position_.x() - 0.5f),
            (bounds.height() - destination.height()) * (position_.y() - 0.5f));
    }
    if (filter_) {
        SkPaint paint;
        paint.setColorFilter(filter_);
        canvas.drawImageRect(image_, destination, sampling, &paint);
    } else {
        canvas.drawImageRect(image_, destination, sampling);
    }
}

}
