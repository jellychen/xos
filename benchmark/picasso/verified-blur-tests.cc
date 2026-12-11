/**
 * @file verified-blur-tests.cc
 * @brief Checks cached filter transfers against direct convolution through persistent aliases.
 */

#include "components/picasso/picasso.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include <stdexcept>
#include <utility>

namespace XOS::Picasso::Benchmark {
namespace {

/**
 * @brief Exercises cached and direct filtering for scanline tails and page-size boundaries.
 * @param width Visible pixels per row.
 * @param height Visible rows.
 */
void CheckCachedRaster(int width, int height) {
    Image              source(width, height), output(width, height), reference(width, height);
    const GaussianBlur blur(2.0, BlurQuality::EXACT, BlurEdge::TRANSPARENT);
    BlurWorkspace      workspace;
    const auto         input  = source.Pixels();
    const auto         result = output.Pixels();

    /*
     * Each row repeats exactly, including an arbitrary nonuniform tail.
     * Keep both mutable pointers for the entire lifetime of the cache.
     */
    for (int x = 0; x < width; ++x) {
        input[x] = 0xff000000u | ((static_cast<unsigned>(x) * 2654435761u) & 0xffffffu);
    }
    for (int y = 1; y < height; ++y) {
        std::copy_n(input.begin(), width, input.begin() + static_cast<std::size_t>(y) * width);
    }
    const GaussianBlur alternate(0.5, BlurQuality::EXACT, BlurEdge::CLAMP);
    for (int pass = 0; pass < 16; ++pass) {
        /*
         * Mutate outside the admission samples, first near the vector tail and
         * then in the final partial row group. Force every hit to restore output.
         */
        if (pass == 4 || pass == 10) {
            input[static_cast<std::size_t>(height - 2) * width + width - 1] ^= 0x0007ffff;
        }
        if (pass == 12) {
            input[width + 1] ^= 0x00ffff01;
        }
        std::ranges::fill(result, 0xfd103040u);
        const auto& filter = pass == 3 || pass == 11 ? alternate : blur;
        filter.Apply(source, output);
        filter.Apply(source, reference, workspace);
        if (!std::ranges::equal(result, std::as_const(reference).Pixels()) ||
            std::as_const(output).Pixels().data() != result.data()) {
            throw std::runtime_error(
                "Cached blur failed to restore an independently writable raster");
        }
    }

    /*
     * A write to any copy must leave both the immutable result and the original
     * source intact, even across partial pages and overlapping filter lifetimes.
     */
    const ImageSnapshot snapshot(source);
    const auto          retained = blur.Apply(snapshot);
    blur.Apply(snapshot, output);
    result.front() ^= 0x00ff0000;
    result.back() ^= 0x000000ff;
    if (result.front() == retained->Row(0).front() ||
        result.back() == retained->Row(height - 1).back()) {
        throw std::runtime_error("Cache and destination share writable pixels");
    }
    blur.Apply(snapshot, output);
    blur.Apply(source, reference, workspace);
    if (!std::ranges::equal(result, std::as_const(reference).Pixels())) {
        throw std::runtime_error("Snapshot copy failed after editing its destination");
    }
    /*
     * Repeatedly edit one location, then move the edit to a different page and the
     * trailing partial page. A stale mapping hint must still restore the whole image.
     */
    if (result.size_bytes() >= 1024 * 1024) {
        for (int pass = 0; pass < 32; ++pass) {
            const auto index = pass < 16 ? result.size() / 3 : result.size() - 1;
            result[index] ^= 0x00182436u;
            if (pass >= 24) {
                result.front() ^= 0x00070301u;
            }
            blur.Apply(snapshot, output);
            if (!std::ranges::equal(result, retained->Pixels())) {
                throw std::runtime_error("Sparse edits to cached output survived a transfer");
            }
        }
    }
}

/**
 * @brief Computes a separable reference pass in ascending tap order, rounding after each axis.
 * @param source Input BGRA bytes.
 * @param target Output of equal dimensions.
 * @param sigma Positive standard deviation in pixels, or zero for an identity pass.
 * @param horizontal Selects the axis along which to sample.
 * @param edge Out-of-image extension.
 */
void ReferenceAxis(
    const Image& source,
    Image&       target,
    double       sigma,
    bool         horizontal,
    BlurEdge     edge) {
    if (sigma == 0.0) {
        source.CopyTo(target);
        return;
    }
    const int           radius = static_cast<int>(std::ceil(3 * sigma));
    std::vector<double> weights(2 * radius + 1);
    double              total = 0;
    for (int t = -radius; t <= radius; ++t) {
        const double offset = t / sigma;
        weights[t + radius] = std::exp(-0.5 * offset * offset);
        total += weights[t + radius];
    }
    for (auto& weight : weights) {
        weight /= total;
    }
    const auto pixels = source.Pixels();
    for (int y = 0; y < source.Height(); ++y) {
        auto row = target.Row(y);
        for (int x = 0; x < source.Width(); ++x) {
            std::array<double, 4> sums{};
            for (int t = -radius; t <= radius; ++t) {
                int sx = horizontal ? x + t : x;
                int sy = horizontal ? y : y + t;
                if (edge == BlurEdge::TRANSPARENT &&
                    (sx < 0 || sy < 0 || sx >= source.Width() || sy >= source.Height())) {
                    continue;
                }
                sx               = std::clamp(sx, 0, source.Width() - 1);
                sy               = std::clamp(sy, 0, source.Height() - 1);
                const auto pixel = pixels[static_cast<std::size_t>(sy) * source.Width() + sx];
                for (unsigned c = 0; c < 4; ++c) {
                    sums[c] += ((pixel >> (8 * c)) & 255u) * weights[t + radius];
                }
            }
            std::uint32_t pixel = 0;
            for (unsigned c = 0; c < 4; ++c) {
                pixel |= static_cast<std::uint32_t>(sums[c] + 0.5) << (8 * c);
            }
            row[x] = pixel;
        }
    }
}

/**
 * @brief Checks every byte across partial matrix tiles, extension rules and workspace reuse.
 * @param width Number of input columns.
 * @param height Number of rows including a partial final band.
 * @param sigmaX Horizontal standard deviation.
 * @param sigmaY Vertical standard deviation.
 * @param workspace Scratch retained across changes of image size, edge and coefficients.
 */
void CheckExactRaster(
    int            width,
    int            height,
    double         sigmaX,
    double         sigmaY,
    BlurWorkspace& workspace) {
    Image input(width, height), intermediate(width, height), expected(width, height),
        actual(width, height);
    std::uint32_t state = 739127;
    for (const auto edge : {BlurEdge::TRANSPARENT, BlurEdge::CLAMP}) {
        for (auto& pixel : input.Pixels()) {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            const unsigned alpha = state >> 24;
            pixel                = (alpha << 24) | (((((state >> 16) & 255) * alpha) / 255) << 16) |
                    (((((state >> 8) & 255) * alpha) / 255) << 8) | ((state & 255) * alpha / 255);
        }
        ReferenceAxis(input, intermediate, sigmaX, true, edge);
        ReferenceAxis(intermediate, expected, sigmaY, false, edge);
        const GaussianBlur blur(sigmaX, sigmaY, BlurQuality::EXACT, edge);
        blur.Apply(input, actual, workspace);
        if (!std::ranges::equal(actual.Pixels(), expected.Pixels())) {
            throw std::runtime_error("Separate exact blur disagrees with ordered convolution");
        }
        blur.Apply(input, input, workspace);
        if (!std::ranges::equal(input.Pixels(), expected.Pixels())) {
            throw std::runtime_error("In-place exact blur disagrees with ordered convolution");
        }
    }
}

/**
 * @brief Places an impulse on both sides of a half-byte boundary inside and between tile anchors.
 * @param crossing Standard deviation where the center coefficient times 255 crosses a half-integer.
 * @param lower Expected byte on the lower side of the crossing.
 */
void CheckHalfByte(double crossing, unsigned lower) {
    Image         source(139, 17), output(139, 17);
    BlurWorkspace workspace;
    for (int y = 0; y < source.Height(); ++y) {
        auto row = source.Row(y);
        std::ranges::fill(row, 0u);
        row[(13 * y + 7) % source.Width()] = 0xffffffffu;
    }
    for (const double offset : {-1e-9, 1e-9}) {
        GaussianBlur(crossing + offset, 0, BlurQuality::EXACT, BlurEdge::TRANSPARENT)
            .Apply(source, output, workspace);
        const unsigned expected = (lower + (offset < 0)) * 0x01010101u;
        for (int y = 0; y < source.Height(); ++y) {
            if (output.Row(y)[(13 * y + 7) % source.Width()] != expected) {
                throw std::runtime_error("Exact blur crossed a half-byte rounding boundary");
            }
        }
    }
}

}

/**
 * @brief Covers exact filter tiles, rounding boundaries and verified output cache transfers.
 */
void TestVerifiedBlur() {
    BlurWorkspace workspace;
    CheckHalfByte(8.15268534691291, 12);
    CheckHalfByte(67.99935605304981, 1);
    CheckExactRaster(31, 15, 4, 0, workspace);
    CheckExactRaster(32, 16, 4, 0, workspace);
    CheckExactRaster(33, 17, 7.75, 16, workspace);
    CheckExactRaster(137, 37, 8, 32, workspace);
    CheckExactRaster(129, 43, 39.75, 4.5, workspace);
    CheckExactRaster(67, 161, 0, 96, workspace);
    CheckExactRaster(259, 19, 256, 0, workspace);
    CheckCachedRaster(3, 19);
    CheckCachedRaster(33, 35);
    CheckCachedRaster(1031, 259);
}

}
