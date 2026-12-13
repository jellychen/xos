/**
 * @file paint.cc
 * @brief Value-style drawing and stroke configuration.
 */

#include "paint.h"
#include "../effect/image-effects.h"
#include "../images/image-pattern.h"

#include "composite.h"
#include "failure.h"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace XOS::Picasso {

/**
 * @brief Selects a premultiplied solid color.
 * @param premultipliedColor Native 0xAARRGGBB word.
 */
void Paint::SetColor(std::uint32_t premultipliedColor) noexcept {
    color_ = premultipliedColor;
    pattern_.reset();
    gradient_.reset();
}

/**
 * @brief Converts straight color to a premultiplied source once.
 * @param red Red byte.
 * @param green Green byte.
 * @param blue Blue byte.
 * @param alpha Opacity byte.
 */
void Paint::SetColor(
    std::uint8_t red,
    std::uint8_t green,
    std::uint8_t blue,
    std::uint8_t alpha) noexcept {
    const auto rgb = (std::uint32_t(red) << 16) | (std::uint32_t(green) << 8) | blue;
    SetColor((std::uint32_t(alpha) << 24) | Detail::ScalePixel(rgb, alpha));
}

/**
 * @brief Retains a gradient that remains valid for saved copies of the paint.
 * @param gradient Gradient with its sampling coordinate mapping.
 */
void Paint::SetGradient(const Gradient& gradient) {
    SetGradient(Gradient(gradient));
}

/**
 * @brief Prepares a transferred shader once and shares it with copies of the paint.
 * @param gradient Gradient supplying the retained stop data.
 */
void Paint::SetGradient(Gradient&& gradient) {
    auto retained = std::make_shared<Gradient>(std::move(gradient));
    retained->PrepareSamples();
    gradient_ = std::move(retained);
    pattern_.reset();
}

/**
 * @brief Takes one image snapshot and shares it across subsequent copies of the paint.
 * @param image Input pixels.
 * @param extend Pattern extension.
 * @param imageToUser Image-to-user coordinates.
 */
void Paint::SetImagePattern(const Image& image, ImageExtend extend, const Affine& imageToUser) {
    pattern_ = std::make_shared<const Detail::ImagePattern>(image, extend, imageToUser);
    gradient_.reset();
}

/**
 * @brief Selects which parts of a path are painted.
 * @param style Fill or stroke selection.
 */
void Paint::SetStyle(PaintStyle style) noexcept {
    style_ = style;
}

/**
 * @brief Sets the rule for combining destination and source pixels.
 * @param operation Blend operator.
 */
void Paint::SetOperator(BlendOperator operation) noexcept {
    operation_ = operation;
}

/**
 * @brief Sets geometric coverage sampling.
 * @param mode Coverage mode.
 */
void Paint::SetAntialias(Antialias mode) noexcept {
    antialias_ = mode;
}

/**
 * @brief Selects analytic or binary coverage.
 * @param enabled Whether to use analytic edge areas.
 */
void Paint::SetAntialias(bool enabled) noexcept {
    SetAntialias(enabled ? Antialias::GRAY : Antialias::NONE);
}

/**
 * @brief Reports the configured antialias mode.
 * @return Active coverage mode.
 */
Antialias Paint::GetAntialias() const noexcept {
    return antialias_;
}

/**
 * @brief Changes the winding rule for path interiors.
 * @param rule Interior rule.
 */
void Paint::SetFillRule(FillRule rule) noexcept {
    fill_rule_ = rule;
}

/**
 * @brief Copies stroke settings and retains immutable dash storage.
 * @param style Stroke parameters including any borrowed dash lengths.
 */
void Paint::SetStrokeStyle(const StrokeStyle& style) {
    /*
     * Allocate first so copying a dash pattern cannot partially update the paint.
     */
    auto copy       = style.dashes_.empty() ? std::shared_ptr<const std::vector<double>>{}
                                            : std::make_shared<const std::vector<double>>(
                                            style.dashes_.begin(), style.dashes_.end());
    stroke_         = style;
    dashes_         = std::move(copy);
    stroke_.dashes_ = dashes_ ? std::span<const double>(*dashes_) : std::span<const double>{};
}

/**
 * @brief Changes width without allocating or modifying other stroke options.
 * @param width Stroke width in user units.
 */
void Paint::SetStrokeWidth(double width) noexcept {
    stroke_.width_ = width;
}

/**
 * @brief Stores the coverage multiplier.
 * @param opacity Opacity byte for drawing or restoring a layer.
 */
void Paint::SetOpacity(std::uint8_t opacity) noexcept {
    opacity_ = opacity;
}

/**
 * @brief Stores the image reconstruction filter.
 * @param filter Sampling rule for DrawImage.
 */
void Paint::SetImageFilter(ImageFilter filter) noexcept {
    image_filter_ = filter;
}

/**
 * @brief Stores the requested maximum curve deviation.
 * @param tolerance Curve tolerance in raster or stroke units.
 * @throws std::invalid_argument If the tolerance is outside the rasterizer domain.
 */
void Paint::SetTolerance(double tolerance) {
    if (!(std::isfinite(tolerance) && tolerance >= 1.0 / 65536.0)) {
        Detail::Fail<std::invalid_argument>("Picasso paint tolerance out of range");
    }
    tolerance_ = tolerance;
}

/**
 * @brief Copies or clears the layer color transform.
 * @param filter Optional color matrix.
 */
void Paint::SetLayerColorFilter(const ColorFilter* filter) {
    layer_color_filter_ = filter ? std::make_shared<const ColorFilter>(*filter) : nullptr;
}

/**
 * @brief Copies or clears the foreground filter.
 * @param blur Optional content blur settings.
 */
void Paint::SetContentBlur(const GaussianBlur* blur) {
    content_blur_ = blur ? std::make_shared<const GaussianBlur>(*blur) : nullptr;
}

/**
 * @brief Copies or clears the backdrop filter.
 * @param blur Optional background blur settings.
 */
void Paint::SetBackgroundBlur(const GaussianBlur* blur) {
    background_blur_ = blur ? std::make_shared<const GaussianBlur>(*blur) : nullptr;
}

/**
 * @brief Retain an independent copy of nonempty image effects.
 * @param effects Borrowed builder or null to restore direct sampling.
 * @throws std::bad_alloc On sequence allocation failure.
 */
void Paint::SetImageEffects(const ImageEffects* effects) {
    image_effects_ =
        effects && !effects->IsEmpty() ? std::make_shared<const ImageEffects>(*effects) : nullptr;
}

}
