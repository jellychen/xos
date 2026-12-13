/**
 * @file layer-blur.cc
 * @brief Progressive two-to-one sampling and bilinear reconstruction of wide layer blurs.
 */

#include "layer-blur.h"

#include <algorithm>
#include <bit>
#include <cstdint>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Average one pair of rows using two independent packed channel pairs.
 * @param image Source image at the preceding level.
 * @param clamp Replicate a missing last row or column when true.
 * @return The next level, retaining incomplete edge blocks.
 * @throws std::bad_alloc If allocating the output fails.
 */
std::unique_ptr<Image> Reduce(const Image& image, bool clamp) {
    const int width = image.Width(), height = image.Height();
    auto      level = std::make_unique<Image>((width + 1) / 2, (height + 1) / 2, 0);
    /*
     * Channel pairs have 16 bits per lane. A bias of one rounds exact
     * half ties down, matching the pattern sampler on the device.
     */
    constexpr unsigned kPair = 0x00ff00ffu;
    for (int y = 0; y < height; y += 2) {
        const auto a      = image.Row(y);
        const auto b      = image.Row(std::min(y + 1, height - 1));
        auto       result = level->Row(y / 2);
        const bool bottom = clamp || y + 1 < height;
        for (int x = 0; x < width; x += 2) {
            const bool right = clamp || x + 1 < width;
            const int  next  = std::min(x + 1, width - 1);
            const auto p = a[x], q = right ? a[next] : 0u;
            const auto r = bottom ? b[x] : 0u, s = bottom && right ? b[next] : 0u;
            const auto rb = (p & kPair) + (q & kPair) + (r & kPair) + (s & kPair);
            const auto ag =
                ((p >> 8) & kPair) + ((q >> 8) & kPair) + ((r >> 8) & kPair) + ((s >> 8) & kPair);
            result[x / 2] =
                (((rb + 0x10001u) >> 2) & kPair) | ((((ag + 0x10001u) >> 2) & kPair) << 8);
        }
    }
    return level;
}

/**
 * @brief Expand one pair of premultiplied channels using exact integer weights.
 * @param a Top left packed pair.
 * @param b Top right packed pair.
 * @param c Bottom left packed pair.
 * @param d Bottom right packed pair.
 * @param x Horizontal right weight.
 * @param y Vertical bottom weight.
 * @param unit Common power-of-two weight denominator.
 * @param shift Number of bits in the product denominator.
 * @return Two rounded channels occupying the low bytes of two 16-bit lanes.
 */
inline unsigned Mix(
    unsigned a,
    unsigned b,
    unsigned c,
    unsigned d,
    unsigned x,
    unsigned y,
    unsigned unit,
    unsigned shift) noexcept {
    /*
     * The largest combined denominator is 1024. Separate 32-bit lanes for
     * the second interpolation prevent carries from changing another channel.
     */
    constexpr unsigned kPair  = 0x00ff00ffu;
    const unsigned     top    = (a & kPair) * (unit - x) + (b & kPair) * x;
    const unsigned     bottom = (c & kPair) * (unit - x) + (d & kPair) * x;
    const unsigned     bias   = (1u << (shift - 1)) - 1;
    const unsigned     lo     = (top & 65535u) * (unit - y) + (bottom & 65535u) * y;
    const unsigned     hi     = (top >> 16) * (unit - y) + (bottom >> 16) * y;
    return ((lo + bias) >> shift) | (((hi + bias) >> shift) << 16);
}

}

/**
 * @brief Bound the reduced kernel without changing the public exact convolution.
 * @param blur Requested layer blur or null.
 * @param width Visible columns in the isolated foreground.
 * @param height Visible rows in the isolated foreground.
 * @return A shared plan when both axes justify reducing the layer.
 */
std::optional<LayerBlur> LayerBlur::Resolve(const GaussianBlur* blur, int width, int height) {
    /*
     * Small crops and narrow axes retain the original filter. Excessive
     * decimation perpendicular to an anisotropic blur destroys fine detail.
     */
    if (!blur || blur->quality_ != BlurQuality::FAST || width < 128 || height < 128 ||
        std::int64_t(width) * height < 65536) {
        return std::nullopt;
    }
    const auto [small, large] = std::minmax(blur->sigma_x_, blur->sigma_y_);
    if (small < 8 || large > 64 || small * 2 < large) {
        return std::nullopt;
    }
    int scale = 2;
    while (large > 4 * scale) {
        scale *= 2;
    }
    return LayerBlur{
        scale,
        GaussianBlur(
            blur->sigma_x_ / scale, blur->sigma_y_ / scale, BlurQuality::EXACT, blur->edge_),
        blur->edge_ == BlurEdge::CLAMP};
}

/**
 * @brief Downsample progressively, convolve in both directions and reconstruct once.
 * @param image Original foreground in local coordinates.
 * @return Filtered image on the same pixel grid.
 * @throws std::bad_alloc If creating a level or the result fails.
 */
std::unique_ptr<Image> LayerBlur::Apply(const Image& image) const {
    auto level = Reduce(image, clamp_);
    for (int factor = 2; factor < scale_; factor *= 2) {
        level = Reduce(*level, clamp_);
    }
    kernel_.Apply(*level, *level);
    auto result = std::make_unique<Image>(image.Width(), image.Height(), 0);

    /*
     * Use doubled pixel centers. The leading unit keeps the numerator
     * nonnegative even when the first sample straddles the image boundary.
     */
    const unsigned unit = 2 * scale_, bits = std::countr_zero(unit);
    const int      width = level->Width(), height = level->Height();
    for (int y = 0; y < image.Height(); ++y) {
        const unsigned v      = 2u * y + 1 + scale_;
        const int      row    = int(v >> bits) - 1;
        const auto     top    = level->Row(std::max(0, row));
        const auto     bottom = level->Row(std::min(row + 1, height - 1));
        const bool     first = clamp_ || row >= 0, last = clamp_ || row + 1 < height;
        auto           output = result->Row(y);
        for (int x = 0; x < image.Width(); ++x) {
            const unsigned u    = 2u * x + 1 + scale_;
            const int      col  = int(u >> bits) - 1;
            const int      left = std::max(0, col), right = std::min(col + 1, width - 1);
            const bool     before = clamp_ || col >= 0, after = clamp_ || col + 1 < width;
            const auto a = first && before ? top[left] : 0u, b = first && after ? top[right] : 0u;
            const auto c      = last && before ? bottom[left] : 0u,
                       d      = last && after ? bottom[right] : 0u;
            const unsigned fx = u & (unit - 1), fy = v & (unit - 1);
            output[x] = Mix(a, b, c, d, fx, fy, unit, bits * 2) |
                        (Mix(a >> 8, b >> 8, c >> 8, d >> 8, fx, fy, unit, bits * 2) << 8);
        }
    }
    return result;
}

}
