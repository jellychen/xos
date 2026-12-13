/**
 * @file composite.cc
 * @brief Portable source-over arithmetic and optional SIMD dispatch.
 */

#include "composite.h"
#include "blend-color.h"
#include "../opt/fill.h"
#include "../opt/fill-workers.h"

#if defined(XOS_PICASSO_SIMD)
#include "../opt/composite-opt.h"
#endif

#include <algorithm>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Adds two premultiplied pixels with independent saturation in each channel.
 * @param source Premultiplied source word.
 * @param destination Premultiplied destination word.
 * @return Packed saturated sum.
 */
std::uint32_t AddPixels(std::uint32_t source, std::uint32_t destination) noexcept {
    std::uint32_t result = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        const unsigned sum = ((source >> shift) & 255u) + ((destination >> shift) & 255u);
        result |= std::min(sum, 255u) << shift;
    }
    return result;
}

/**
 * @brief Restricts the source to the remaining alpha before applying coverage.
 * @param source Full-coverage premultiplied pixel.
 * @param destination Premultiplied pixel under the source.
 * @param coverage Shape or mask weight in byte units.
 * @return The destination plus the covered fraction of the admissible source.
 */
std::uint32_t
SaturatePixel(std::uint32_t source, std::uint32_t destination, unsigned coverage) noexcept {
    const unsigned available = 255 - (destination >> 24);
    const unsigned alpha     = source >> 24;
    if (!available || !alpha) {
        return destination;
    }
    if (alpha <= available) {
        return destination + (coverage == 255 ? source : ScalePixel(source, coverage));
    }

    /*
     * The channel product fits in 24 bits. Retain the exact fraction until
     * the last division so a partial mask cannot fill all remaining alpha.
     * No byte can overflow since each channel is bounded by its alpha.
     */
    const unsigned weight  = available * coverage;
    const unsigned divisor = alpha * 255;
    std::uint32_t  result  = destination + (((weight + 127) / 255) << 24);
    for (unsigned shift = 0; shift < 24; shift += 8) {
        const unsigned channel = (source >> shift) & 255;
        result += ((channel * weight + divisor / 2) / divisor) << shift;
    }
    return result;
}

/**
 * @brief Evaluates a Porter-Duff operator for a fully covered pixel.
 * @param source Premultiplied source word.
 * @param destination Premultiplied destination word.
 * @param operation Operator evaluated inside the shape.
 * @return Result for full coverage.
 */
std::uint32_t
Evaluate(std::uint32_t source, std::uint32_t destination, BlendOperator operation) noexcept {
    const unsigned sourceAlpha      = source >> 24;
    const unsigned destinationAlpha = destination >> 24;
    switch (operation) {
    case BlendOperator::CLEAR:       return 0;
    case BlendOperator::SOURCE:      return source;
    case BlendOperator::SOURCE_OVER: return source + ScalePixel(destination, 255 - sourceAlpha);
    case BlendOperator::SOURCE_IN:   return ScalePixel(source, destinationAlpha);
    case BlendOperator::SOURCE_OUT:  return ScalePixel(source, 255 - destinationAlpha);
    case BlendOperator::SOURCE_ATOP:
        return ScalePixel(source, destinationAlpha) + ScalePixel(destination, 255 - sourceAlpha);
    case BlendOperator::DESTINATION: return destination;
    case BlendOperator::DESTINATION_OVER:
        return destination + ScalePixel(source, 255 - destinationAlpha);
    case BlendOperator::DESTINATION_IN:  return ScalePixel(destination, sourceAlpha);
    case BlendOperator::DESTINATION_OUT: return ScalePixel(destination, 255 - sourceAlpha);
    case BlendOperator::DESTINATION_ATOP:
        return ScalePixel(destination, sourceAlpha) + ScalePixel(source, 255 - destinationAlpha);
    case BlendOperator::XOR:
        return ScalePixel(source, 255 - destinationAlpha) +
               ScalePixel(destination, 255 - sourceAlpha);
    case BlendOperator::ADD:      return AddPixels(source, destination);
    case BlendOperator::SATURATE: return SaturatePixel(source, destination, 255);
    case BlendOperator::MULTIPLY: {
        const auto    outerSource      = ScalePixel(source, 255 - destinationAlpha);
        const auto    outerDestination = ScalePixel(destination, 255 - sourceAlpha);
        std::uint32_t overlap          = 0;
        for (unsigned shift = 0; shift < 32; shift += 8) {
            const unsigned product = ((source >> shift) & 255) * ((destination >> shift) & 255);
            overlap |= ((product + 127) / 255) << shift;
        }
        return AddPixels(AddPixels(outerSource, outerDestination), overlap);
    }
    case BlendOperator::SCREEN:
    case BlendOperator::OVERLAY:
    case BlendOperator::DARKEN:
    case BlendOperator::LIGHTEN:
    case BlendOperator::COLOR_DODGE:
    case BlendOperator::COLOR_BURN:
    case BlendOperator::HARD_LIGHT:
    case BlendOperator::SOFT_LIGHT:
    case BlendOperator::DIFFERENCE:
    case BlendOperator::EXCLUSION:
    case BlendOperator::HSL_HUE:
    case BlendOperator::HSL_SATURATION:
    case BlendOperator::HSL_COLOR:
    case BlendOperator::HSL_LUMINOSITY: return BlendColor(source, destination, operation);
    }
    return destination;
}

}

/**
 * @brief Implements source-over with a constant partially transparent source.
 * @param destination Destination words in image order.
 * @param color Premultiplied ARGB source.
 */
void BlendScalar(std::span<std::uint32_t> destination, std::uint32_t color) noexcept {
    /*
     * Premultiplication guarantees every result byte fits without cross-lane carry.
     */
    const unsigned inverseAlpha = 255 - (color >> 24);
    for (std::uint32_t& pixel : destination) {
        pixel = color + ScalePixel(pixel, inverseAlpha);
    }
}

/**
 * @brief Selects the replacement, no-op, or source-over path.
 * @param destination Destination words in image order.
 * @param color Premultiplied ARGB source.
 */
void BlendSpan(std::span<std::uint32_t> destination, std::uint32_t color) noexcept {
    const unsigned alpha = color >> 24;
    if (alpha == 255) {
        FillPixels(destination, color);
    } else if (alpha != 0) {
#if defined(XOS_PICASSO_SIMD)
        const static auto kernel = SelectBlendKernel();
        kernel(destination, color);
#else
        BlendScalar(destination, color);
#endif
    }
}

/**
 * @brief Composites each source pixel over the corresponding destination pixel.
 * @param destination Premultiplied destination pixels.
 * @param source Premultiplied source pixels.
 */
void BlendImageScalar(
    std::span<std::uint32_t>       destination,
    std::span<const std::uint32_t> source) noexcept {
    for (std::size_t index = 0; index < destination.size(); ++index) {
        const auto pixel   = source[index];
        destination[index] = pixel + ScalePixel(destination[index], 255 - (pixel >> 24));
    }
}

namespace {

/**
 * @brief Returns the chosen image blend implementation for this process.
 * @return Kernel accepting a pair of contiguous premultiplied spans.
 */
auto ImageKernel() noexcept {
#if defined(XOS_PICASSO_SIMD)
    static const auto kernel = SelectImageBlendKernel();
    return kernel;
#else
    return &BlendImageScalar;
#endif
}

}

/**
 * @brief Uses the target baseline kernel for a premultiplied image source.
 * @param destination Premultiplied destination pixels.
 * @param source Premultiplied source pixels.
 */
void BlendImageSpan(
    std::span<std::uint32_t>       destination,
    std::span<const std::uint32_t> source) noexcept {
    ImageKernel()(destination, source);
}

/**
 * @brief Blends rectangles while resolving the SIMD kernel only once per blit.
 * @param destination First pixel of the destination rectangle.
 * @param destinationStride Number of destination pixels per native scanline.
 * @param source First pixel of the source rectangle.
 * @param sourceStride Number of source pixels per native scanline.
 * @param width Number of covered columns.
 * @param height Number of covered rows.
 * @param coverage Uniform opacity after geometric clipping.
 * @param operation Selected compositing rule.
 */
void CompositeImageRows(
    std::span<std::uint32_t>       destination,
    std::size_t                    destinationStride,
    std::span<const std::uint32_t> source,
    std::size_t                    sourceStride,
    std::size_t                    width,
    std::size_t                    height,
    unsigned                       coverage,
    BlendOperator                  operation) noexcept {
    if (coverage == 255 && operation == BlendOperator::SOURCE_OVER) {
        const auto blend = ImageKernel();
        ForPixelRows(width, height, [&](std::size_t first, std::size_t end) noexcept {
            if (sourceStride == width && destinationStride == width) {
                const auto count = (end - first) * width;
                blend(
                    destination.subspan(first * width, count),
                    source.subspan(first * width, count));
            } else {
                for (auto row = first; row < end; ++row) {
                    blend(
                        destination.subspan(row * destinationStride, width),
                        source.subspan(row * sourceStride, width));
                }
            }
        });
        return;
    }
    if (destinationStride == width && sourceStride == width) {
        CompositeImageSpan(
            destination.first(width * height), source.first(width * height), coverage, operation);
        return;
    }
    for (std::size_t row = 0; row < height; ++row) {
        CompositeImageSpan(
            destination.subspan(row * destinationStride, width),
            source.subspan(row * sourceStride, width),
            coverage,
            operation);
    }
}

/**
 * @brief Blends a pixel with the shape's analytic coverage.
 * @param destination Premultiplied destination word.
 * @param source Premultiplied source word.
 * @param coverage Shape coverage, in [0, 255].
 * @param operation Requested operator.
 * @return Updated premultiplied pixel.
 */
std::uint32_t CompositePixel(
    std::uint32_t destination,
    std::uint32_t source,
    unsigned      coverage,
    BlendOperator operation) noexcept {
    if (coverage == 0 || operation == BlendOperator::DESTINATION) {
        return destination;
    }
    if (coverage == 255) {
        return Evaluate(source, destination, operation);
    }
    if (operation == BlendOperator::SOURCE_OVER) {
        /*
         * Apply the mask before blending to match the optimized solid-source path.
         */
        const auto masked = ScalePixel(source, coverage);
        return masked + ScalePixel(destination, 255 - (masked >> 24));
    }
    if (!RequiresPostBlendCoverage(operation)) {
        return CompositeMaskedPixel(destination, source, coverage, operation);
    }
    const auto blended = Evaluate(source, destination, operation);
    return ScalePixel(blended, coverage) + ScalePixel(destination, 255 - coverage);
}

/**
 * @brief Uses direct copy or SIMD source-over for fully covered image spans.
 * @param destination Writable premultiplied pixels.
 * @param source Distinct premultiplied input of equal length.
 * @param coverage Coverage shared by all pixels.
 * @param operation Blend rule.
 */
void CompositeImageSpan(
    std::span<std::uint32_t>       destination,
    std::span<const std::uint32_t> source,
    unsigned                       coverage,
    BlendOperator                  operation) noexcept {
    if (coverage == 255 && operation == BlendOperator::SOURCE) {
        std::ranges::copy(source, destination.begin());
    } else if (coverage == 255 && operation == BlendOperator::SOURCE_OVER) {
        BlendImageSpan(destination, source);
    } else if (coverage != 0) {
        for (std::size_t x = 0; x < destination.size(); ++x) {
            destination[x] = CompositePixel(destination[x], source[x], coverage, operation);
        }
    }
}

/**
 * @brief Preserves mask precision for wide blends and source replacement.
 * @param destination Current destination pixel.
 * @param source Premultiplied source pixel.
 * @param mask Alpha coverage from the mask.
 * @param operation Compositing rule for the masked source.
 * @return Result before geometric clipping.
 */
std::uint32_t CompositeMaskedPixel(
    std::uint32_t destination,
    std::uint32_t source,
    unsigned      mask,
    BlendOperator operation) noexcept {
    if (mask == 255) {
        return Evaluate(source, destination, operation);
    }
    if (RequiresPostBlendCoverage(operation)) {
        return CompositePixel(destination, source, mask, operation);
    }
    if (UsesWideBlend(operation)) {
        return BlendColor(source, destination, operation, mask);
    }
    if (operation == BlendOperator::SATURATE) {
        return SaturatePixel(source, destination, mask);
    }
    return Evaluate(ScalePixel(source, mask), destination, operation);
}

}
