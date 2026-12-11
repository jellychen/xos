/**
 * @file color-filter.cc
 * @brief Alpha-correct grayscale and general color matrix transforms.
 */

#include "color-filter.h"

#include "../core/failure.h"
#include "../opt/grayscale.h"
#include "../opt/invert.h"
#include "../opt/saturation.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <stdexcept>

namespace XOS::Picasso {

namespace {

/**
 * @brief Converts a normalized channel to a byte with saturation.
 * @param value Normalized channel.
 * @return Quantized byte.
 */
unsigned ChannelByte(double value) noexcept {
    return static_cast<unsigned>(std::clamp(value, 0.0, 1.0) * 255.0 + 0.5);
}

}

/**
 * @brief Validates the coefficients before committing a general transform.
 * @param matrix Four RGBA rows with biases.
 */
ColorFilter::ColorFilter(const std::array<double, 20>& matrix) : matrix_(matrix) {
    /*
     * Bound the sum of five products so accumulation cannot overflow.
     */
    for (double value : matrix_) {
        if (!std::isfinite(value) || std::abs(value) > 1e100) {
            Detail::Fail<std::invalid_argument>("Picasso color filter coefficient out of range");
        }
    }
}

/**
 * @brief Creates a specialized pixel transform.
 * @param kind Pixel kernel selected by the factory.
 */
ColorFilter::ColorFilter(Kind kind) noexcept : kind_(kind) {
}

/**
 * @brief Selects the integer luminance kernel.
 * @return Fast grayscale filter.
 */
ColorFilter ColorFilter::Grayscale() noexcept {
    return ColorFilter(Kind::GRAYSCALE);
}

/**
 * @brief Builds the saturation matrix using the same weights as grayscale.
 * @param amount Saturation multiplier.
 * @return Matrix preserving alpha.
 */
ColorFilter ColorFilter::Saturation(double amount) {
    if (amount == 1.0) {
        return ColorFilter(Kind::IDENTITY);
    }
    if (amount == 0.0) {
        return Grayscale();
    }
    if (amount > 0.0 && amount <= 16.0 && std::floor(amount * 256) == amount * 256) {
        ColorFilter filter(Kind::SATURATION);
        filter.saturation_ = static_cast<int>(amount * 256);
        return filter;
    }
    if (!(amount >= 0.0)) {
        Detail::Fail<std::invalid_argument>("Picasso saturation must be nonnegative");
    }
    /*
     * Match the fixed-point grayscale weights so changing saturation is continuous.
     */
    const double r = (54.0 / 256) * (1.0 - amount);
    const double g = (183.0 / 256) * (1.0 - amount);
    const double b = (19.0 / 256) * (1.0 - amount);
    return ColorFilter(
        {r + amount, g, b, 0, 0, r, g + amount, b, 0, 0, r, g, b + amount, 0, 0, 0, 0, 0, 1, 0});
}

/**
 * @brief Builds a straight RGB complement with an unchanged alpha row.
 * @return Inversion filter.
 */
ColorFilter ColorFilter::Invert() noexcept {
    return ColorFilter(Kind::INVERT);
}

/**
 * @brief Processes the contiguous image while keeping RGB premultiplied.
 * @param image Target image.
 */
void ColorFilter::Apply(Image& image) const noexcept {
    if (image.StridePixels() == static_cast<std::size_t>(image.Width())) {
        ApplyPixels(image.Pixels(), image.Pixels());
        return;
    }
    for (int y = 0; y < image.Height(); ++y) {
        const auto row = image.Row(y);
        ApplyPixels(row, row);
    }
}

/**
 * @brief Fuses pixel reads, filtering and the final store, including aliased images.
 * @param source Premultiplied input.
 * @param destination Writable output of the same extent.
 * @throws std::invalid_argument If image extents differ.
 */
void ColorFilter::Apply(const Image& source, Image& destination) const {
    if (source.Width() != destination.Width() || source.Height() != destination.Height()) {
        Detail::Fail<std::invalid_argument>("Picasso color filter image sizes differ");
    }
    if (source.StridePixels() != static_cast<std::size_t>(source.Width()) ||
        destination.StridePixels() != static_cast<std::size_t>(destination.Width())) {
        source.CopyTo(destination);
        Apply(destination);
        return;
    }
    auto                                  input  = source.Pixels();
    const auto                            output = destination.Pixels();
    const std::less<const std::uint32_t*> before;
    if (!input.empty() && input.data() != output.data() &&
        before(input.data(), output.data() + output.size()) &&
        before(output.data(), input.data() + input.size())) {
        /*
         * Normalize a partial overlap before the SIMD kernel begins writing.
         */
        std::memmove(output.data(), input.data(), input.size_bytes());
        input = output;
    }
    ApplyPixels(input, output);
}

/**
 * @brief Transforms pixels with the same rounding for disjoint and identical ranges.
 * @param source Input words.
 * @param destination Output words.
 */
void ColorFilter::ApplyPixels(
    std::span<const std::uint32_t> source,
    std::span<std::uint32_t>       destination) const noexcept {
    if (kind_ == Kind::IDENTITY) {
        if (source.data() != destination.data()) {
            std::ranges::copy(source, destination.begin());
        }
        return;
    }
    if (kind_ == Kind::SATURATION) {
        Detail::AdjustSaturation(source, destination, saturation_);
        return;
    }
    if (kind_ == Kind::INVERT) {
        Detail::InvertPixels(source, destination);
        return;
    }
    if (kind_ == Kind::GRAYSCALE) {
        Detail::Grayscale(source, destination);
        return;
    }
    for (std::size_t x = 0; x < source.size(); ++x) {
        const auto pixel = source[x];
        /*
         * Read straight channels, then use the new alpha to premultiply output.
         */
        const unsigned alpha = pixel >> 24;
        const double   scale = alpha == 0 ? 0.0 : 1.0 / alpha;
        const double   r     = ((pixel >> 16) & 255) * scale;
        const double   g     = ((pixel >> 8) & 255) * scale;
        const double   b     = (pixel & 255) * scale;
        const double   a     = alpha / 255.0;
        /**
         * @brief Applies one row of the matrix in straight RGBA.
         * @param offset Starting coefficient index.
         * @return Filtered normalized channel before clamping.
         */
        const auto channel = [&](int offset) {
            return matrix_[offset] * r + matrix_[offset + 1] * g + matrix_[offset + 2] * b +
                   matrix_[offset + 3] * a + matrix_[offset + 4];
        };
        const unsigned opacity = ChannelByte(channel(15));
        const double   weight  = opacity / 255.0;
        /**
         * @brief Clamps and premultiplies one filtered color channel.
         * @param value Normalized straight value before clamping.
         * @return Rounded premultiplied byte.
         */
        const auto premultiply = [weight](double value) {
            return ChannelByte(std::clamp(value, 0.0, 1.0) * weight);
        };
        destination[x] = (opacity << 24) | (premultiply(channel(0)) << 16) |
                         (premultiply(channel(5)) << 8) | premultiply(channel(10));
    }
}

}
