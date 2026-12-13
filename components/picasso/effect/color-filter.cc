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

    /*
     * Detect the matrix form as well as the factory call so equivalent
     * transforms agree at ties. Leave unit opacity on the identity path.
     */
    const double opacity = matrix_[18];
    if (opacity >= 0 && opacity < 1 &&
        matrix_ == std::array<double, 20>{1, 0, 0, 0, 0, 0, 1, 0, 0,       0,
                                          0, 0, 1, 0, 0, 0, 0, 0, opacity, 0}) {
        kind_ = Kind::OPACITY;
        return;
    }
    /*
     * A channel selection commutes with premultiplication when alpha is
     * unchanged. Require exact coefficients so a near-identity matrix still
     * receives the full double-precision evaluation.
     */
    constexpr std::array<double, 5> kAlpha{0, 0, 0, 1, 0};
    if (!std::equal(kAlpha.begin(), kAlpha.end(), matrix_.begin() + 15)) {
        return;
    }
    /*
     * A common RGB slope with unchanged alpha can be applied directly to
     * bytes. Keeping the bias in half-steps of 1/256 makes contrast about
     * mid-gray exact, even when the result falls on a rounding boundary.
     * Limit both coefficients so signed products and their sum fit in int.
     */
    const double gain = matrix_[0], bias = matrix_[4];
    if ((gain != 1 || bias != 0) && std::abs(gain) <= 16 && std::abs(bias) <= 16 &&
        std::trunc(gain * 512) == gain * 512 && std::trunc(bias * 512) == bias * 512 &&
        matrix_ == std::array<double, 20>{gain, 0, 0,    0, bias, 0, gain, 0, 0, bias,
                                          0,    0, gain, 0, bias, 0, 0,    0, 1, 0}) {
        gain_ = static_cast<int>(gain * 512);
        bias_ = static_cast<int>(bias * 512);
        kind_ = Kind::RGB_SCALE;
        return;
    }
    for (unsigned row = 0; row < 3; ++row) {
        const auto begin   = matrix_.begin() + row * 5;
        const auto channel = std::find(begin, begin + 3, 1.0);
        if (channel == begin + 3 || std::count(begin, begin + 5, 0.0) != 4) {
            return;
        }
        shifts_[2 - row] = 8 * (2 - unsigned(channel - begin));
    }
    kind_ = shifts_ == std::array<unsigned, 3>{0, 8, 16} ? Kind::IDENTITY : Kind::REMAP;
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
 * @brief Multiply straight RGB by a nonnegative exposure factor.
 * @param amount Brightness multiplier, one for identity.
 * @return A filter evaluated in normalized straight RGBA.
 * @throws std::invalid_argument Negative, nonfinite or excessive multiplier.
 */
ColorFilter ColorFilter::Brightness(double amount) {
    if (!(amount >= 0)) {
        Detail::Fail<std::invalid_argument>("Picasso brightness must be nonnegative");
    }
    return ColorFilter({amount, 0, 0, 0, 0, 0, amount, 0, 0, 0, 0, 0, amount, 0, 0, 0, 0, 0, 1, 0});
}

/**
 * @brief Scale straight RGB around mid-gray.
 * @param amount Contrast multiplier, zero for flat gray and one for identity.
 * @return A filter evaluated in normalized straight RGBA.
 * @throws std::invalid_argument Negative, nonfinite or excessive multiplier.
 */
ColorFilter ColorFilter::Contrast(double amount) {
    if (!(amount >= 0)) {
        Detail::Fail<std::invalid_argument>("Picasso contrast must be nonnegative");
    }
    /*
     * Keeping the fixed point at 0.5 avoids a bias on translucent colors.
     */
    const double bias = 0.5 * (1.0 - amount);
    return ColorFilter(
        {amount, 0, 0, 0, bias, 0, amount, 0, 0, bias, 0, 0, amount, 0, bias, 0, 0, 0, 1, 0});
}

/**
 * @brief Scale alpha before repremultiplying the straight color.
 * @param amount Alpha multiplier in [0, 1].
 * @return A filter evaluated in normalized straight RGBA.
 * @throws std::invalid_argument Nonfinite or out-of-range multiplier.
 */
ColorFilter ColorFilter::Opacity(double amount) {
    if (!(amount >= 0 && amount <= 1)) {
        Detail::Fail<std::invalid_argument>("Picasso image opacity must be in [0, 1]");
    }
    return ColorFilter({1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, amount, 0});
}

/**
 * @brief Interpolate between the original colors and a warm sepia transform.
 * @param amount Strength in [0, 1], zero for identity.
 * @return A filter evaluated in normalized straight RGBA.
 * @throws std::invalid_argument Nonfinite or out-of-range strength.
 */
ColorFilter ColorFilter::Sepia(double amount) {
    if (!(amount >= 0 && amount <= 1)) {
        Detail::Fail<std::invalid_argument>("Picasso sepia strength must be in [0, 1]");
    }
    /*
     * Interpolate matrix coefficients before clamping to the output gamut.
     */
    const double keep = 1 - amount;
    return ColorFilter(
        {keep + .393 * amount,
         .769 * amount,
         .189 * amount,
         0,
         0,
         .349 * amount,
         keep + .686 * amount,
         .168 * amount,
         0,
         0,
         .272 * amount,
         .534 * amount,
         keep + .131 * amount,
         0,
         0,
         0,
         0,
         0,
         1,
         0});
}

/**
 * @brief Rotate hue in straight RGB while retaining the input alpha.
 * @param radians Signed rotation angle in radians.
 * @return A filter evaluated in normalized straight RGBA.
 * @throws std::invalid_argument Nonfinite rotation angle.
 */
ColorFilter ColorFilter::HueRotate(double radians) {
    if (!std::isfinite(radians)) {
        Detail::Fail<std::invalid_argument>("Picasso hue angle must be finite");
    }
    if (radians == 0) {
        return ColorFilter(Kind::IDENTITY);
    }
    /*
     * The SVG hue rotation matrix preserves neutral colors. Compute the
     * trigonometric coefficients once per filter, outside the pixel loop.
     */
    const double c = std::cos(radians), s = std::sin(radians);
    return ColorFilter(
        {.213 + .787 * c - .213 * s,
         .715 - .715 * c - .715 * s,
         .072 - .072 * c + .928 * s,
         0,
         0,
         .213 - .213 * c + .143 * s,
         .715 + .285 * c + .140 * s,
         .072 - .072 * c - .283 * s,
         0,
         0,
         .213 - .213 * c - .787 * s,
         .715 - .715 * c + .715 * s,
         .072 + .928 * c + .072 * s,
         0,
         0,
         0,
         0,
         0,
         1,
         0});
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
    /*
     * Expensive transforms on flat layers often see identical adjacent
     * scanlines. Reuse only verified rows from disjoint images. In-place
     * operation must never compare against data already transformed.
     */
    const auto width = static_cast<std::size_t>(source.Width());
    if (input.data() != output.data() && width >= 64 && source.Height() >= 2 &&
        (kind_ == Kind::MATRIX || kind_ == Kind::SATURATION)) {
        const auto bytes = width * sizeof(std::uint32_t);
        for (std::size_t offset = 0; offset < input.size(); offset += width) {
            if (offset &&
                std::memcmp(input.data() + offset, input.data() + offset - width, bytes) == 0) {
                std::memcpy(output.data() + offset, output.data() + offset - width, bytes);
            } else {
                ApplyPixels(input.subspan(offset, width), output.subspan(offset, width));
            }
        }
        return;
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
    if (kind_ == Kind::OPACITY) {
        /*
         * Quantize alpha first, as in the general RGBA path. The second
         * conversion is an exact rational in byte space. For example, 5/6
         * of a new alpha of 3 must round to 3 even for aliased buffers.
         */
        const double multiplier = matrix_[18];
        for (std::size_t x = 0; x < source.size(); ++x) {
            const auto pixel   = source[x];
            const auto alpha   = pixel >> 24;
            const auto opacity = static_cast<unsigned>(alpha * multiplier + 0.5);
            if (opacity == 0) {
                destination[x] = 0;
                continue;
            }
            /**
             * @brief Premultiply one color by the quantized output alpha.
             * @details The shift selects a source byte in the packed input word.
             */
            const auto channel = [&](unsigned shift) {
                const auto value = (pixel >> shift) & 255;
                return std::min((value * opacity + alpha / 2) / alpha, opacity);
            };
            destination[x] = (opacity << 24) | (channel(16) << 16) | (channel(8) << 8) | channel(0);
        }
        return;
    }
    if (kind_ == Kind::RGB_SCALE) {
        /*
         * Premultiplication moves the straight RGB bias into an alpha term.
         * Rounding once in byte space avoids the half-level error from a
         * floating-point divide by alpha followed by a multiply.
         */
        for (std::size_t x = 0; x < source.size(); ++x) {
            const auto pixel  = source[x];
            const int  alpha  = int(pixel >> 24);
            const int  offset = alpha * bias_ + 256;
            /**
             * @brief Scale and clamp the source byte selected by the bit shift.
             */
            const auto channel = [&](unsigned shift) {
                const int value = int((pixel >> shift) & 255) * gain_ + offset;
                return static_cast<unsigned>(std::clamp(value >> 9, 0, alpha));
            };
            destination[x] =
                (pixel & 0xff000000u) | (channel(16) << 16) | (channel(8) << 8) | channel(0);
        }
        return;
    }
    if (kind_ == Kind::REMAP) {
        /*
         * Load the complete premultiplied word before writing an aliased output.
         */
        const auto [blue, green, red] = shifts_;
        for (std::size_t x = 0; x < source.size(); ++x) {
            const auto pixel = source[x];
            destination[x]   = (pixel & 0xff000000u) | (((pixel >> red) & 255) << 16) |
                             (((pixel >> green) & 255) << 8) | ((pixel >> blue) & 255);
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
         * @details The offset identifies the first coefficient. The result is unclamped.
         */
        const auto channel = [&](int offset) {
            return matrix_[offset] * r + matrix_[offset + 1] * g + matrix_[offset + 2] * b +
                   matrix_[offset + 3] * a + matrix_[offset + 4];
        };
        const unsigned opacity = ChannelByte(channel(15));
        const double   weight  = opacity / 255.0;

        /**
         * @brief Clamps and premultiplies one filtered color channel.
         * @details Convert the normalized straight value to a rounded premultiplied byte.
         */
        const auto premultiply = [weight](double value) {
            return ChannelByte(std::clamp(value, 0.0, 1.0) * weight);
        };
        destination[x] = (opacity << 24) | (premultiply(channel(0)) << 16) |
                         (premultiply(channel(5)) << 8) | premultiply(channel(10));
    }
}

}
