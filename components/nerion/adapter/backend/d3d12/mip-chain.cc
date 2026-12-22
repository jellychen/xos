/**
 * @file mip-chain.cc
 * @brief Match a centered linear minification kernel and preserve sRGB texture semantics.
 */

#include "mip-chain.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>

namespace XOS::Nerion::Detail::D3D {
namespace {

/**
 * @brief Decode sRGB bytes once per process instead of evaluating gamma at every input sample.
 * @return Lookup indexed by the encoded byte.
 */
const std::array<float, 256>& SrgbDecode() {
    static const auto table = [] {
        std::array<float, 256> result{};
        for (unsigned i = 0; i < result.size(); ++i) {
            const auto x = float(i) / 255.0f;
            result[i]    = x < 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
        }
        return result;
    }();
    return table;
}

std::uint8_t EncodeSrgb(float value) {
    const auto encoded = value < 0.0031308f ? 12.92f * value
                                             : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
    return static_cast<std::uint8_t>(std::clamp(encoded, 0.0f, 1.0f) * 255.0f + 0.5f);
}

// The transfer function is monotone. Only buckets crossing a byte boundary
// need the original pow and rounding. No interpolation of encoded values.
std::uint8_t SrgbByte(float value) {
    constexpr unsigned buckets = 4096;
    static const auto table = [] {
        std::array<std::uint8_t, buckets + 1> result{};
        for (unsigned i = 0; i <= buckets; ++i) {
            result[i] = EncodeSrgb(float(i) / buckets);
        }
        return result;
    }();
    const auto i = std::min(unsigned(value * buckets), buckets - 1);
    return table[i] == table[i + 1] ? table[i] : EncodeSrgb(value);
}

// Sum two independent pairs of byte channels in 16-bit lanes. A sum never
// exceeds 1020, leaving room for round-to-nearest-even without a carry.
void HalveLinear(const Image& source, Image& result) {
    const auto load = [](const std::uint8_t* data) {
        std::uint32_t word;
        std::memcpy(&word, data, sizeof(word));
        return word;
    };
    constexpr auto mask = 0x00ff00ffu;
    const auto average = [](std::uint32_t sum) {
        const auto odd = (sum >> 2) & 0x00010001u;
        return ((sum + 0x00010001u + odd) >> 2) & mask;
    };
    auto* output = result.pixels_.data();
    const auto stride = std::size_t(source.size_.width_) * 4;
    for (int y = 0; y < result.size_.height_; ++y) {
        const auto* top = source.pixels_.data() + 2 * y * stride;
        const auto* bottom = top + stride;
        for (int x = 0; x < result.size_.width_; ++x) {
            const auto a = load(top);
            const auto b = load(top + 4);
            const auto c = load(bottom);
            const auto d = load(bottom + 4);
            const auto lo = average((a & mask) + (b & mask) + (c & mask) + (d & mask));
            const auto hi = average(((a >> 8) & mask) + ((b >> 8) & mask) +
                                    ((c >> 8) & mask) + ((d >> 8) & mask));
            const std::uint32_t pixel = lo | (hi << 8);
            std::memcpy(output, &pixel, sizeof(pixel));
            top += 8;
            bottom += 8;
            output += 4;
        }
    }
}

/**
 * @brief Resample the next native mip extent at normalized destination pixel centers.
 * @param source Previous mip level with tightly packed RGBA bytes.
 * @param srgb Whether RGB needs conversion before and after filtering.
 * @return Next tightly packed image with one or both dimensions reduced by half.
 */
Image Downsample(const Image& source, bool srgb) {
    const PixelSize size{
        std::max(1, source.size_.width_ / 2), std::max(1, source.size_.height_ / 2)};
    Image result{size, std::vector<std::uint8_t>(std::size_t(size.width_) * size.height_ * 4)};
    if (!srgb && source.size_.width_ % 2 == 0 && source.size_.height_ % 2 == 0) {
        HalveLinear(source, result);
        return result;
    }
    const auto& decode = SrgbDecode();
    const float scaleX = float(source.size_.width_) / size.width_;
    const float scaleY = float(source.size_.height_) / size.height_;
    /*
     * Exact halving places each filter center between two texels per axis.
     * A unit axis repeats its only texel and keeps the same four-tap weights.
     */
    const bool uniform = (scaleX == 2.0f || scaleX == 1.0f) &&
                         (scaleY == 2.0f || scaleY == 1.0f);

    /*
     * Odd extents use the same normalized footprint as a filtered texture copy. Keep the
     * last row or column clamped when an input dimension is already one texel.
     */
    for (int y = 0; y < size.height_; ++y) {
        const float sampleY = (y + 0.5f) * scaleY - 0.5f;
        const auto  y0      = int(sampleY);
        const auto  y1      = std::min(y0 + 1, source.size_.height_ - 1);
        const auto  row0    = std::size_t(y0) * source.size_.width_ * 4;
        const auto  row1    = std::size_t(y1) * source.size_.width_ * 4;
        for (int x = 0; x < size.width_; ++x) {
            const float sampleX = (x + 0.5f) * scaleX - 0.5f;
            const auto  x0      = int(sampleX);
            const auto  x1      = std::min(x0 + 1, source.size_.width_ - 1);
            const auto  a       = row0 + 4 * x0;
            const auto  b       = row0 + 4 * x1;
            const auto  c       = row1 + 4 * x0;
            const auto  d       = row1 + 4 * x1;
            const auto  output  = 4 * (std::size_t(y) * size.width_ + x);
            for (unsigned i = 0; i < 4; ++i) {
                const bool nonlinear = srgb && i < 3;
                /*
                 * Round exact half-byte ties to even. Always rounding upward drifts
                 * the signed normals at every mip and displaces specular highlights.
                 * The two low bits hold the remainder. Add one extra unit for an
                 * odd quotient so that only odd ties round up.
                 */
                if (uniform && !nonlinear) {
                    const unsigned sum = source.pixels_[a + i] + source.pixels_[b + i] +
                                         source.pixels_[c + i] + source.pixels_[d + i];
                    const unsigned odd = (sum >> 2) & 1u;
                    result.pixels_[output + i] = static_cast<std::uint8_t>((sum + 1u + odd) >> 2);
                    continue;
                }
                if (uniform) {
                    // Decoded samples are finite and nonnegative. Preserve the
                    // two interpolation stages and rounding of the general path.
                    const auto midpoint = [](float x, float y) { return x + 0.5f * (y - x); };
                    const auto top = midpoint(decode[source.pixels_[a + i]],
                                              decode[source.pixels_[b + i]]);
                    const auto bottom = midpoint(decode[source.pixels_[c + i]],
                                                 decode[source.pixels_[d + i]]);
                    result.pixels_[output + i] = SrgbByte(midpoint(top, bottom));
                    continue;
                }
                const auto read      = [&](std::size_t offset) {
                    const auto value = source.pixels_[offset + i];
                    return nonlinear ? decode[value] : float(value) / 255.0f;
                };
                const auto top    = std::lerp(read(a), read(b), sampleX - x0);
                const auto bottom = std::lerp(read(c), read(d), sampleX - x0);
                const auto value  = std::lerp(top, bottom, sampleY - y0);
                result.pixels_[output + i] = nonlinear
                    ? SrgbByte(value)
                    : static_cast<std::uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
        }
    }
    return result;
}

}  // namespace

/**
 * @brief Generate only levels requested by the sampler and absent from the source.
 * @param source Shared texture with an immutable base image.
 * @return Additional RGBA8 images, from the first reduction through 1x1.
 */
std::vector<Image> GenerateMipChain(const Texture& source) {
    if (source.IsRgba16f() || !source.MipImages().empty() ||
        source.Sampling().mipmap_ == TextureSampling::Mipmap::NONE) {
        return {};
    }
    const auto& base   = source.GetImage();
    const auto  levels = std::bit_width(unsigned(std::max(base.size_.width_, base.size_.height_)));
    const bool  srgb   = source.ColorSpace() == TextureColorSpace::SRGB;
    std::vector<Image> result;
    result.reserve(levels - 1);
    for (unsigned level = 1; level < levels; ++level) {
        result.push_back(Downsample(result.empty() ? base : result.back(), srgb));
    }
    return result;
}

}  // namespace XOS::Nerion::Detail::D3D
