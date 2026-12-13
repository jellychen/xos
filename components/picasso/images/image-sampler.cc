/**
 * @file image-sampler.cc
 * @brief Nearest and bilinear sampling of premultiplied images.
 */

#include "image-sampler.h"

#include <algorithm>
#include <cmath>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Interpolates premultiplied channels without converting to straight alpha.
 * @param a Upper-left source pixel.
 * @param b Upper-right source pixel.
 * @param c Lower-left source pixel.
 * @param d Lower-right source pixel.
 * @param x Horizontal fraction toward the right.
 * @param y Vertical fraction toward the bottom.
 * @return Result rounded independently per channel.
 */
std::uint32_t Interpolate(
    std::uint32_t a,
    std::uint32_t b,
    std::uint32_t c,
    std::uint32_t d,
    double        x,
    double        y) noexcept {
    std::uint32_t result = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        const double top    = std::lerp(double((a >> shift) & 255), double((b >> shift) & 255), x);
        const double bottom = std::lerp(double((c >> shift) & 255), double((d >> shift) & 255), x);
        result |= static_cast<std::uint32_t>(std::lerp(top, bottom, y) + 0.5) << shift;
    }
    return result;
}

/**
 * @brief Resolves one continuous source coordinate before selecting filter taps.
 * @param value Position along an image axis.
 * @param size Positive pixel extent.
 * @param extend Pattern extension.
 * @return Mapped position within one period or within the transparent filter margin.
 */
double ExtendAxis(double value, int size, ImageExtend extend) noexcept {
    if (extend == ImageExtend::NONE || extend == ImageExtend::PAD) {
        return std::clamp(value, -1.0, double(size) + 1);
    }
    const double period = extend == ImageExtend::REPEAT ? double(size) : 2.0 * size;
    if (value < 0 || value >= period) {
        value = std::fmod(value, period);
        if (value < 0) {
            value += period;
        }
    }
    return value;
}

/**
 * @brief Maps an adjacent texel at a pattern edge or returns a transparent sentinel.
 * @param tap Texel number following coordinate reduction.
 * @param size Positive axis extent.
 * @param extend Pattern extension.
 * @return Valid texel number or -1.
 */
int ResolveTap(std::int64_t tap, int size, ImageExtend extend) noexcept {
    if (tap >= 0 && tap < size) {
        return static_cast<int>(tap);
    }
    if (extend == ImageExtend::NONE) {
        return -1;
    }
    if (extend == ImageExtend::REPEAT) {
        return tap < 0 ? size - 1 : 0;
    }
    if (extend == ImageExtend::REFLECT) {
        const auto end = 2LL * size;
        return tap < 0 || tap >= end ? 0 : static_cast<int>(end - 1 - tap);
    }
    return tap < 0 ? 0 : size - 1;
}

}

/**
 * @brief Stores an image reference and sampling transformation for a draw.
 * @param image Source image.
 * @param deviceToImage Mapping from device to image coordinates.
 * @param filter Resampling rule.
 * @param extend Source extension outside the image rectangle.
 * @param pattern Whether the samples come from a pattern brush.
 */
ImageSampler::ImageSampler(
    const Image&               image,
    const Affine&              deviceToImage,
    ImageFilter                filter,
    std::optional<ImageExtend> extend,
    bool                       pattern) noexcept
    : image_(image),
      device_to_image_(deviceToImage),
      filter_(filter),
      extend_(extend),
      pattern_(pattern && extend.has_value()) {
}

/**
 * @brief Maps and clamps sample positions before reading source pixels.
 * @param point Sample point in device coordinates.
 * @return Premultiplied sampled color.
 */
std::uint32_t ImageSampler::Sample(Point point) const noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    /*
     * Finite patterns round each multiply before addition. Periodic patterns
     * use fused evaluation and round again when translating into the tile.
     * Masks and ordinary images retain the double-precision sample grid.
     */
    const auto& m = device_to_image_;
    Point       mapped;
    if (pattern_ && filter_ == ImageFilter::NEAREST) {
        const float x = float(point.x_), y = float(point.y_);
        if (*extend_ == ImageExtend::NONE || *extend_ == ImageExtend::PAD) {
            mapped = {
                x * float(m.xx_) + (y * float(m.xy_) + float(m.tx_)),
                x * float(m.yx_) + (y * float(m.yy_) + float(m.ty_))};
        } else {
            mapped = {
                std::fma(x, float(m.xx_), std::fma(y, float(m.xy_), float(m.tx_))),
                std::fma(x, float(m.yx_), std::fma(y, float(m.yy_), float(m.ty_)))};
        }
    } else {
        mapped = m.Map(point);
    }
    if (!std::isfinite(mapped.x_) || !std::isfinite(mapped.y_)) {
        return 0;
    }
    const auto pixels = image_.Pixels();
    const auto width  = image_.StridePixels();
    const int  maxX   = image_.Width() - 1;
    const int  maxY   = image_.Height() - 1;
    if (width == 0 || maxY < 0) {
        return 0;
    }
    if (extend_) {
        const double x = ExtendAxis(mapped.x_, image_.Width(), *extend_);
        const double y = ExtendAxis(mapped.y_, image_.Height(), *extend_);
        /**
         * @brief Reads one extended texel for nearest or bilinear filtering.
         * @details Resolve the reduced column and row independently. Return
         * transparent black if either tap lies outside a nonextended image.
         */
        const auto read = [&](std::int64_t column, std::int64_t row) -> std::uint32_t {
            const int sx = ResolveTap(column, image_.Width(), *extend_);
            const int sy = ResolveTap(row, image_.Height(), *extend_);
            return sx < 0 || sy < 0 ? 0 : pixels[static_cast<std::size_t>(sy) * width + sx];
        };
        if (pattern_ && filter_ == ImageFilter::NEAREST) {
            if (*extend_ == ImageExtend::NONE &&
                (x < 0 || y < 0 || x >= image_.Width() || y >= image_.Height())) {
                return 0;
            }
            /*
             * An exact repeat seam belongs to the first texel. Interior
             * integer coordinates select the preceding texel.
             */
            return read(
                std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(float(x))) - 1),
                std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(float(y))) - 1));
        }
        if (filter_ == ImageFilter::NEAREST) {
            return read(
                static_cast<std::int64_t>(std::ceil(x)) - 1,
                static_cast<std::int64_t>(std::ceil(y)) - 1);
        }
        const auto x0 = static_cast<std::int64_t>(std::floor(x - 0.5));
        const auto y0 = static_cast<std::int64_t>(std::floor(y - 0.5));
        /*
         * Eleven fractional bits keep both interpolation axes inside
         * a 32-bit accumulator. Round once, preserving the lower byte
         * at exact half-way seams. Alpha masks retain their seven-bit grid.
         */
        const unsigned bits  = pattern_ ? 11 : 7;
        const unsigned scale = 1u << bits;
        const unsigned bias  = pattern_ ? (scale * scale / 2 - 1) : 0;
        const auto     wx    = static_cast<unsigned>((x - 0.5 - x0) * scale);
        const auto     wy    = static_cast<unsigned>((y - 0.5 - y0) * scale);
        const auto     a = read(x0, y0), b = read(x0 + 1, y0), c = read(x0, y0 + 1),
                   d         = read(x0 + 1, y0 + 1);
        std::uint32_t result = 0;
        for (unsigned shift = 0; shift < 32; shift += 8) {
            const unsigned top    = ((a >> shift) & 255) * (scale - wx) + ((b >> shift) & 255) * wx;
            const unsigned bottom = ((c >> shift) & 255) * (scale - wx) + ((d >> shift) & 255) * wx;
            result |= ((top * (scale - wy) + bottom * wy + bias) >> (2 * bits)) << shift;
        }
        return result;
    }
    if (filter_ == ImageFilter::NEAREST) {
        const auto x = static_cast<int>(std::clamp(mapped.x_, 0.0, static_cast<double>(maxX)));
        const auto y = static_cast<int>(std::clamp(mapped.y_, 0.0, static_cast<double>(maxY)));
        return pixels[static_cast<std::size_t>(y) * width + x];
    }

    /*
     * Integer-valued image coordinates describe edges; linear sampling is centered on pixels.
     */
    const double x      = std::clamp(mapped.x_ - 0.5, 0.0, static_cast<double>(maxX));
    const double y      = std::clamp(mapped.y_ - 0.5, 0.0, static_cast<double>(maxY));
    const auto   x0     = static_cast<int>(x);
    const auto   y0     = static_cast<int>(y);
    const auto   x1     = std::min(x0 + 1, maxX);
    const auto   y1     = std::min(y0 + 1, maxY);
    const auto   top    = static_cast<std::size_t>(y0) * width;
    const auto   bottom = static_cast<std::size_t>(y1) * width;
    return Interpolate(
        pixels[top + x0],
        pixels[top + x1],
        pixels[bottom + x0],
        pixels[bottom + x1],
        x - x0,
        y - y0);
}

}
