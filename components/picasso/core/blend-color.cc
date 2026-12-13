/**
 * @file blend-color.cc
 * @brief Separable and nonseparable blend functions for premultiplied ARGB.
 */

#include "blend-color.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Straight normalized color in RGB order.
 */
using Rgb = std::array<double, 3>;

/**
 * @brief Reads normalized RGB when the pixel alpha is positive.
 * @param pixel Premultiplied ARGB pixel.
 * @param alpha Nonzero alpha byte.
 * @return Straight RGB components.
 */
Rgb Unpremultiply(std::uint32_t pixel, unsigned alpha) noexcept {
    /*
     * A rounded reciprocal multiplied by its denominator can be just below
     * one. Burn and dodge branch on this endpoint, so preserve it exactly
     * for saturated channels while sharing one reciprocal for the others.
     */
    const double scale = 1.0 / alpha;
    /**
     * @brief Normalize one channel, preserving exact black and white.
     * @details The channel byte cannot exceed the premultiplied alpha.
     */
    const auto normalize = [alpha, scale](unsigned channel) {
        return channel == alpha ? 1.0 : channel * scale;
    };
    return {normalize((pixel >> 16) & 255), normalize((pixel >> 8) & 255), normalize(pixel & 255)};
}

/**
 * @brief Computes PDF blend luminosity in the working RGB space.
 * @param color Straight RGB.
 * @return Weighted luminosity.
 */
double Luminosity(const Rgb& color) noexcept {
    return 0.30 * color[0] + 0.59 * color[1] + 0.11 * color[2];
}

/**
 * @brief Computes the spread of straight color components.
 * @param color Straight RGB.
 * @return Difference between the maximum and minimum component.
 */
double Saturation(const Rgb& color) noexcept {
    const auto [low, high] = std::minmax({color[0], color[1], color[2]});
    return high - low;
}

/**
 * @brief Assigns saturation while retaining relative channel ordering.
 * @param color Straight color supplying hue.
 * @param saturation Desired component spread.
 * @return Color with zero minimum component and the specified spread.
 */
Rgb SetSaturation(Rgb color, double saturation) noexcept {
    const auto [low, high] = std::minmax({color[0], color[1], color[2]});
    if (high == low) {
        return {};
    }
    for (double& component : color) {
        component = (component - low) * (saturation / (high - low));
    }
    return color;
}

/**
 * @brief Shifts luminosity and scales chroma into the unit RGB cube.
 * @param color Straight RGB components.
 * @param luminosity Desired weighted luminosity.
 * @return Color with the requested luminosity and preserved hue.
 */
Rgb SetLuminosity(Rgb color, double luminosity) noexcept {
    const double shift = luminosity - Luminosity(color);
    for (double& component : color) {
        component += shift;
    }
    const auto [low, high] = std::minmax({color[0], color[1], color[2]});
    const double scale     = low < 0    ? luminosity / (luminosity - low)
                             : high > 1 ? (1 - luminosity) / (high - luminosity)
                                        : 1.0;
    for (double& component : color) {
        component = luminosity + (component - luminosity) * scale;
    }
    return color;
}

/**
 * @brief Applies the hard-light function with the source as the branch selector.
 * @param s Straight source channel.
 * @param d Straight backdrop channel.
 * @return Blended straight component.
 */
double HardLight(double s, double d) noexcept {
    return s <= 0.5 ? 2 * s * d : 1 - 2 * (1 - s) * (1 - d);
}

/**
 * @brief Evaluates a separable mode in straight color space.
 * @param s Straight source component.
 * @param d Straight backdrop component.
 * @param operation Separable blend mode.
 * @return Blended component.
 */
double BlendChannel(double s, double d, BlendOperator operation) noexcept {
    switch (operation) {
    case BlendOperator::SCREEN:      return s + d - s * d;
    case BlendOperator::OVERLAY:     return HardLight(d, s);
    case BlendOperator::DARKEN:      return std::min(s, d);
    case BlendOperator::LIGHTEN:     return std::max(s, d);
    case BlendOperator::COLOR_DODGE: return d <= 0 ? 0 : s >= 1 ? 1 : std::min(1.0, d / (1 - s));
    case BlendOperator::COLOR_BURN:  return d >= 1 ? 1 : s <= 0 ? 0 : 1 - std::min(1.0, (1 - d) / s);
    case BlendOperator::HARD_LIGHT:  return HardLight(s, d);
    case BlendOperator::SOFT_LIGHT:  {
        if (s <= 0.5) {
            return d - (1 - 2 * s) * d * (1 - d);
        }
        const double curve = d <= 0.25 ? ((16 * d - 12) * d + 4) * d : std::sqrt(d);
        return d + (2 * s - 1) * (curve - d);
    }
    case BlendOperator::DIFFERENCE: return std::abs(d - s);
    case BlendOperator::EXCLUSION:  return d + s - 2 * d * s;
    default:                        return s;
    }
}

}

/**
 * @brief Blends straight RGB in the overlap and restores both nonoverlapping contributions.
 * @param source Premultiplied source color.
 * @param destination Premultiplied destination color.
 * @param operation Color blend function for the overlap.
 * @param mask Source alpha multiplier retained at full precision for wide blend modes.
 * @return Premultiplied source-over result in native ARGB format.
 */
std::uint32_t BlendColor(
    std::uint32_t source,
    std::uint32_t destination,
    BlendOperator operation,
    unsigned      mask) noexcept {
    const unsigned sa = source >> 24;
    const unsigned da = destination >> 24;
    if (sa == 0 || mask == 0) {
        return destination;
    }
    const Rgb s = Unpremultiply(source, sa);
    const Rgb d = da ? Unpremultiply(destination, da) : Rgb{};
    Rgb       mixed;
    switch (operation) {
    case BlendOperator::HSL_HUE:
        mixed = SetLuminosity(SetSaturation(s, Saturation(d)), Luminosity(d));
        break;
    case BlendOperator::HSL_SATURATION:
        mixed = SetLuminosity(SetSaturation(d, Saturation(s)), Luminosity(d));
        break;
    case BlendOperator::HSL_COLOR:      mixed = SetLuminosity(s, Luminosity(d)); break;
    case BlendOperator::HSL_LUMINOSITY: mixed = SetLuminosity(d, Luminosity(s)); break;
    default:
        for (unsigned i = 0; i < 3; ++i) {
            mixed[i] = BlendChannel(s[i], d[i], operation);
        }
        break;
    }
    const bool wide = UsesWideBlend(operation);
    /*
     * Floating-point modes map the unit interval onto 256 equal-width byte bins.
     * Integer modes round products divided by 255 to the nearest representable channel.
     */
    constexpr float kUnit       = 1.0f / 255.0f;
    const float     weight      = static_cast<float>(mask) * kUnit;
    const float     sourceAlpha = (static_cast<float>(sa) * kUnit) * weight;
    const float     destAlpha   = static_cast<float>(da) * kUnit;
    const unsigned  alpha =
        wide ? std::min(
                   255u,
                   static_cast<unsigned>((sourceAlpha + destAlpha * (1.0f - sourceAlpha)) * 256.0f))
              : sa + da - (sa * da + 127) / 255;
    std::uint32_t result = alpha << 24;
    for (unsigned i = 0; i < 3; ++i) {
        const unsigned shift = 16 - 8 * i;
        const unsigned src   = (source >> shift) & 255;
        const unsigned dst   = (destination >> shift) & 255;
        double         byte;
        if (wide) {
            const float outerSource =
                (static_cast<float>(src) * kUnit * weight) * (1.0f - destAlpha);
            const float outerDest = (static_cast<float>(dst) * kUnit) * (1.0f - sourceAlpha);
            const float overlap   = sourceAlpha * destAlpha * static_cast<float>(mixed[i]);
            byte                  = (outerSource + outerDest + overlap) * 256.0f;
        } else {
            byte = (src * (255 - da) + dst * (255 - sa) + mixed[i] * (sa * da)) / 255.0 + 0.5;
        }
        result |= static_cast<unsigned>(std::clamp(byte, 0.0, double(alpha))) << shift;
    }
    return result;
}

}
