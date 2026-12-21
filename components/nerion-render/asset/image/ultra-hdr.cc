/**
 * @file ultra-hdr.cc
 * @brief Filters the gain image in its encoded domain before recovering linear HDR radiance.
 */

#include "ultra-hdr.h"
#include "decode-jpeg.h"
#include "gain-map-metadata.h"
#include "jpeg-gain-map.h"
#include "../../core/half-radiance.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Pair of source-pixel locations and a weight for one axis of bilinear reconstruction.
 */
struct GainTaps {
    /**
     * @brief Clamped source texel coordinates at either side of the sample center.
     */
    int low_;
    int high_;

    /**
     * @brief Fraction of the high-coordinate sample in the interpolated value.
     */
    double fraction_;
};

/**
 * @brief Limit reconstructed samples to the finite positive range of HDR render targets.
 */
constexpr double kMaximumRadiance = 65504;

/**
 * @brief Find the gain-map texels around a primary pixel center with edge clamping.
 * @param index Destination pixel coordinate measured from the top or left edge.
 * @param scale Gain-map extent divided by primary extent along one axis.
 * @param extent Gain-map width or height.
 * @return Two valid gain-map coordinates and their interpolation coefficient.
 */
GainTaps TapsFor(int index, double scale, int extent) {
    const auto center = std::clamp((index + 0.5) * scale - 0.5, 0.0, double(extent - 1));
    const auto low    = static_cast<int>(center);
    return {low, std::min(low + 1, extent - 1), center - low};
}

/**
 * @brief Convert an encoded SDR sRGB channel to relative linear luminance.
 * @param value Encoded channel in the unit interval.
 * @return Linear value with SDR white at one.
 */
double LinearSrgb(double value) {
    return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
}

/**
 * @brief Recover the transfer curve used by the Three.js r187 XMP reference loader.
 * @param value Recovered reference value on the original 8-bit input scale.
 * @return Relative linear output before representable-range clamping.
 */
double LinearThreeReference(double value) {
    if (value < 255 * 0.04045) {
        return value * 0.000303527;
    }
    // The reference's transfer table truncates indices within its 1024-entry domain.
    const double tableCoordinate = value < 1024 ? std::floor(value) : value;
    return std::pow(tableCoordinate * 0.003717127 + 0.0521327014, 2.4);
}

/**
 * @brief Release the buffer allocated for the decoded floating-point RGB image.
 * @param pixels Storage obtained from a float array allocation.
 */
void FreeRadiance(void* pixels) {
    delete[] static_cast<float*>(pixels);
}

}  // namespace

/**
 * @brief Apply two JPEG images and gain metadata in the specified reconstruction mode.
 * @param bytes Full Ultra HDR container retaining the primary and auxiliary JPEGs.
 * @param mode Full linear SDR-to-HDR recovery or the version-pinned XMP reference mode.
 * @return An owned linear RGB panorama ready for the environment prefilter.
 */
HdrImage DecodeUltraHdr(std::span<const std::uint8_t> bytes, HdrDecodeMode mode) {
    const auto images    = FindJpegGainMap(bytes);
    const bool reference = mode == HdrDecodeMode::THREE_JS_R187;
    // ISO takes precedence for ordinary loading. The r187 fixtures use the Adobe XMP metadata.
    const auto metadata                = !reference && !images.iso_.empty()
                                             ? ReadIsoGainMap(images.iso_)
                                             : ReadXmpGainMap(images.xmp_, reference);
    const auto primary                 = DecodeJpegRgb(images.primary_);
    const auto gain                    = DecodeJpegRgb(images.gain_);
    const auto [width, height]         = primary.size_;
    const auto [gainWidth, gainHeight] = gain.size_;
    if (reference && std::int64_t{width} * gainHeight != std::int64_t{height} * gainWidth) {
        throw std::invalid_argument("Three.js r187 expects matching Ultra HDR image aspect ratios");
    }

    constexpr std::size_t kRgb = 3;
    if (std::size_t(width) >
        std::numeric_limits<std::size_t>::max() / sizeof(float) / kRgb / std::size_t(height)) {
        throw std::invalid_argument("Decoded Ultra HDR panorama exceeds the allocation limit");
    }
    const auto                              count = std::size_t(width) * std::size_t(height) * kRgb;
    std::unique_ptr<float, void (*)(void*)> pixels{new float[count], FreeRadiance};

    std::array<double, 256> linearSdr;
    // The base JPEG contributes the same 256 encoded levels across all three channels.
    for (std::size_t i = 0; i < linearSdr.size(); ++i) {
        linearSdr[i] = LinearSrgb(double(i) / 255);
    }
    std::vector<GainTaps> columns;
    columns.reserve(std::size_t(width));
    const double scaleX = double(gainWidth) / width;
    const double scaleY = double(gainHeight) / height;
    // Pay for horizontal position and clamping once per column, then reuse it for each row.
    for (int x = 0; x < width; ++x) {
        columns.push_back(TapsFor(x, scaleX, gainWidth));
    }
    // Scene lighting uses the full gain independently of the monitor's current HDR headroom.
    const double weight =
        reference
            ? std::clamp(
                  (0.5 * std::log2(1.8) * metadata.alternate_headroom_ - metadata.base_headroom_) /
                      (metadata.alternate_headroom_ - metadata.base_headroom_),
                  0.0,
                  1.0)
            : 1.0;
    auto*       output = pixels.get();
    const auto* base   = primary.pixels_.get();
    for (int y = 0; y < height; ++y) {
        const auto  taps   = TapsFor(y, scaleY, gainHeight);
        const auto* top    = gain.pixels_.get() + std::size_t(taps.low_) * gainWidth * kRgb;
        const auto* bottom = gain.pixels_.get() + std::size_t(taps.high_) * gainWidth * kRgb;
        for (const auto& column : columns) {
            const auto low  = std::size_t(column.low_) * kRgb;
            const auto high = std::size_t(column.high_) * kRgb;
            for (std::size_t c = 0; c < kRgb; ++c) {
                // Resize the gain map before applying its gamma. The reference Canvas exposes
                // sampled bytes, while full HDR can retain fractional gain samples.
                auto encoded = std::lerp(
                    std::lerp(top[low + c], top[high + c], column.fraction_),
                    std::lerp(bottom[low + c], bottom[high + c], column.fraction_),
                    taps.fraction_);
                if (reference) {
                    encoded = std::round(encoded);
                }
                const double unit = encoded / 255;
                const double recovery =
                    metadata.gamma_[c] == 1.0 ? unit : std::pow(unit, 1.0 / metadata.gamma_[c]);
                const double logGain =
                    std::lerp(metadata.minimum_[c], metadata.maximum_[c], recovery);
                // Keep the multiplier finite even when a descriptor requests extreme gain.
                const double gainScale = std::exp2(std::min(logGain * weight, 1023.0));
                const double radiance =
                    reference ? LinearThreeReference(
                                    (*base + 64 * metadata.base_offset_[c]) * gainScale -
                                    64 * metadata.alternate_offset_[c])
                              : (linearSdr[*base] + metadata.base_offset_[c]) * gainScale -
                                    metadata.alternate_offset_[c];
                const auto linear = static_cast<float>(std::clamp(radiance, 0.0, kMaximumRadiance));
                *output++         = reference ? TruncateHalfRadiance(linear) : linear;
                ++base;
            }
        }
    }
    return {primary.size_, std::move(pixels)};
}

}  // namespace XOS::Nerion::Detail
