/**
 * @file paint.h
 * @brief Reusable drawing configuration for a Canvas.
 */

#ifndef XOS_PICASSO_CORE_PAINT_H
#define XOS_PICASSO_CORE_PAINT_H

#include "blend-operator.h"
#include "gradient.h"
#include "../effect/color-filter.h"
#include "../effect/gaussian-blur.h"
#include "../geometry/antialias.h"
#include "../geometry/fill-rule.h"
#include "../geometry/stroke-style.h"
#include "../images/image-filter.h"

#include <memory>
#include <vector>

namespace XOS::Picasso {

class ImageEffects;

namespace Detail {
class ImagePattern;
}

/**
 * @brief Selects whether Canvas draws the interior, stroke outline, or their union.
 */
enum class PaintStyle {
    /**
     * @brief Fill the path interior.
     */
    FILL,

    /**
     * @brief Fill the stroke outline around the path.
     */
    STROKE,

    /**
     * @brief Paint the combined fill and stroke, compositing each pixel once.
     */
    FILL_AND_STROKE,
};

/**
 * @brief Value-style paint with a color or gradient and the settings used to rasterize it.
 */
class Paint {
public:

    /**
     * @brief Creates a gray-antialiased black fill.
     */
    Paint() noexcept = default;

    /**
     * @brief Copies settings and retains shared source and dash storage.
     * @param other Paint to copy.
     */
    Paint(const Paint& other) noexcept = default;

    /**
     * @brief Replaces the settings with a copy of another paint.
     * @param other Paint to copy.
     * @return This paint.
     */
    Paint& operator=(const Paint& other) noexcept = default;

    /**
     * @brief Replaces the current source with a premultiplied color.
     * @param premultipliedColor Color encoded as native 0xAARRGGBB.
     */
    void SetColor(std::uint32_t premultipliedColor) noexcept;

    /**
     * @brief Replaces the current source with a straight RGBA color.
     * @param red Red byte.
     * @param green Green byte.
     * @param blue Blue byte.
     * @param alpha Opacity byte.
     */
    void SetColor(
        std::uint8_t red,
        std::uint8_t green,
        std::uint8_t blue,
        std::uint8_t alpha = 255) noexcept;

    /**
     * @brief Retains a copy of the gradient and its coordinate mapping as the source.
     * @param gradient Source gradient.
     */
    void SetGradient(const Gradient& gradient);

    /**
     * @brief Transfers a newly created gradient and its stop storage into this paint.
     * @param gradient Source whose storage can be reused.
     */
    void SetGradient(Gradient&& gradient);

    /**
     * @brief Takes an immutable snapshot of an image for repeated fills, strokes and masks.
     * @param image Image copied once when preparing the paint.
     * @param extend Extension in both image axes.
     * @param imageToUser Mapping from image pixel edges into user space.
     */
    void SetImagePattern(
        const Image&  image,
        ImageExtend   extend      = ImageExtend::REPEAT,
        const Affine& imageToUser = {});

    /**
     * @brief Chooses the paint operation for Canvas::Draw.
     * @param style Whether to fill, stroke, or combine both outlines.
     */
    void SetStyle(PaintStyle style) noexcept;

    /**
     * @brief Sets the blend operator for covered pixels.
     * @details Zero shape or mask coverage preserves the destination for every operator.
     * To blend the transparent exterior too, set the operator on a saved layer and
     * draw the source into that layer with source-over before restoring it.
     * @param operation Source and destination compositing rule.
     */
    void SetOperator(BlendOperator operation) noexcept;

    /**
     * @brief Sets the edge coverage mode.
     * @param mode Gray coverage or fixed-point binary coverage.
     */
    void SetAntialias(Antialias mode) noexcept;

    /**
     * @brief Switches geometric antialiasing on or off.
     * @param enabled True for analytic gray coverage.
     */
    void SetAntialias(bool enabled) noexcept;

    /**
     * @brief Reads the current edge coverage mode.
     * @return Gray coverage or fixed-point binary coverage.
     */
    [[nodiscard]] Antialias GetAntialias() const noexcept;

    /**
     * @brief Sets the interior rule for filled paths.
     * @param rule Explicit winding convention or PATH to inherit it from the geometry.
     */
    void SetFillRule(FillRule rule) noexcept;

    /**
     * @brief Copies line settings and any referenced dash pattern.
     * @param style Width, joins, caps and optional dash lengths.
     */
    void SetStrokeStyle(const StrokeStyle& style);

    /**
     * @brief Changes only the line width.
     * @param width Stroke width in path units.
     */
    void SetStrokeWidth(double width) noexcept;

    /**
     * @brief Sets coverage opacity for drawing and group compositing.
     * @param opacity Coverage multiplier from 0 to 255.
     */
    void SetOpacity(std::uint8_t opacity) noexcept;

    /**
     * @brief Selects resampling for Canvas::DrawImage.
     * @param filter Pixel sampling under scaling or fractional placement.
     */
    void SetImageFilter(ImageFilter filter) noexcept;

    /**
     * @brief Snapshot effects applied to DrawImage and DrawMask before sampling.
     * @details Stages run in source pixels. Mask drawing extracts alpha after
     * filtering. Layer filters and image patterns have independent settings.
     * @param effects Source stages to copy, or null to clear the sequence.
     * @throws std::bad_alloc If the immutable copy cannot be allocated.
     */
    void SetImageEffects(const ImageEffects* effects);

    /**
     * @brief Sets the curve approximation tolerance for drawing.
     * @param tolerance Maximum deviation in device pixels for fills and user units for strokes.
     * @throws std::invalid_argument If the tolerance is nonfinite or below 1/65536.
     */
    void SetTolerance(double tolerance);

    /**
     * @brief Applies an optional color filter to content when a saved layer is restored.
     * @param filter Color matrix to copy, or null to clear it.
     */
    void SetLayerColorFilter(const ColorFilter* filter);

    /**
     * @brief Blurs isolated layer content before it is composited.
     * @param blur Blur to copy, or null to clear it.
     */
    void SetContentBlur(const GaussianBlur* blur);

    /**
     * @brief Blurs the parent pixels behind the layer independently of its foreground.
     * @param blur Blur to copy, or null to clear it.
     */
    void SetBackgroundBlur(const GaussianBlur* blur);

private:

    friend class Canvas;
    friend class CanvasRecorder;

    /**
     * @brief Solid premultiplied ARGB paint used when no gradient is present.
     */
    std::uint32_t color_ = 0xff000000u;

    /**
     * @brief Optional shared immutable gradient source.
     */
    std::shared_ptr<const Gradient> gradient_;

    /**
     * @brief Immutable pixels and placement shared by copies of the paint.
     */
    std::shared_ptr<const Detail::ImagePattern> pattern_;

    /**
     * @brief Specifies which of the fill and stroke interiors the draw covers.
     */
    PaintStyle style_ = PaintStyle::FILL;

    /**
     * @brief Blend rule applied to covered pixels.
     */
    BlendOperator operation_ = BlendOperator::SOURCE_OVER;

    /**
     * @brief Coverage sampling mode for geometry edges.
     */
    Antialias antialias_ = Antialias::GRAY;

    /**
     * @brief Interior winding rule used for path filling.
     */
    FillRule fill_rule_ = FillRule::PATH;

    /**
     * @brief Stroke dimensions, join, cap and borrowed dash span.
     */
    StrokeStyle stroke_;

    /**
     * @brief Shared storage backing the dash span in the stroke settings.
     */
    std::shared_ptr<const std::vector<double>> dashes_;

    /**
     * @brief Coverage multiplier in [0, 255] for a draw or layer.
     */
    std::uint8_t opacity_ = 255;

    /**
     * @brief Reconstruction filter used for transformed images.
     */
    ImageFilter image_filter_ = ImageFilter::BILINEAR;

    /**
     * @brief Immutable source effects shared with copied paints and recorded commands.
     */
    std::shared_ptr<const ImageEffects> image_effects_;

    /**
     * @brief Maximum curve approximation deviation.
     */
    double tolerance_ = 0.1;

    /**
     * @brief Optional immutable color transformation for the layer foreground.
     */
    std::shared_ptr<const ColorFilter> layer_color_filter_;

    /**
     * @brief Optional blur of the isolated layer contents.
     */
    std::shared_ptr<const GaussianBlur> content_blur_;

    /**
     * @brief Optional blur of the parent raster behind the layer.
     */
    std::shared_ptr<const GaussianBlur> background_blur_;
};

}

#endif
