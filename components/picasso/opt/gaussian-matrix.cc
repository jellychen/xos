/**
 * @file gaussian-matrix.cc
 * @brief Batches neighboring Gaussian outputs using the system matrix kernels.
 */

#include "gaussian-matrix.h"

#ifndef ACCELERATE_NEW_LAPACK
#define ACCELERATE_NEW_LAPACK
#endif
#include <Accelerate/Accelerate.h>

#if defined(__MAC_15_0) || defined(__IPHONE_18_0)
#include <arm_neon.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Output positions and source rows evaluated by one matrix tile.
 */
constexpr int kColumns  = 32;
constexpr int kRows     = 16;
constexpr int kChannels = 4 * kRows;

/**
 * @brief Five interpolation nodes per tile and four adjacent tiles per wide matrix product.
 */
constexpr std::array kNodes{0, 5, 16, 26, 31};
constexpr int        kAnchors   = static_cast<int>(kNodes.size());
constexpr int        kTiles     = 4;
constexpr int        kEdgeWidth = kColumns - 1;
constexpr int        kDigitRows = 3 * kAnchors * kTiles;
using InterpolationFactors      = std::array<std::array<float, kAnchors>, kColumns>;
using ColumnErrors              = std::array<float, kColumns>;

/**
 * @brief Expands one packed pixel to four exactly represented channel values.
 * @param pixel Premultiplied native pixel.
 * @return Four channels in native byte order.
 */
float32x4_t Expand(std::uint32_t pixel) noexcept {
    const auto bytes = vreinterpret_u8_u32(vdup_n_u32(pixel));
    return vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(bytes))));
}

/**
 * @brief Expands scanlines in small column blocks and extends both ends of each scanline.
 * @param input Packed raster.
 * @param width Pixels per row.
 * @param y First scanline of this band.
 * @param rows Number of scanlines in the band.
 * @param radius Number of samples beyond each edge.
 * @param edge Selects transparent or replicated border samples.
 * @param band Expanded sample-major matrix, with all participating rows together.
 * @param padded Optional row-major native copy for refining distant samples.
 */
void PackBand(
    std::span<const std::uint32_t> input,
    std::size_t                    width,
    std::size_t                    y,
    int                            rows,
    std::size_t                    radius,
    BlurEdge                       edge,
    float*                         band,
    std::uint32_t*                 padded) noexcept {
    const auto channels = rows * 4;
    const auto pitch    = width + 2 * radius;
    if (edge == BlurEdge::TRANSPARENT) {
        std::fill_n(band, radius * channels, 0.0f);
        std::fill_n(band + (radius + width) * channels, radius * channels, 0.0f);
    }
    for (int row = 0; row < rows; ++row) {
        const auto pixels = input.subspan((y + row) * width, width);
        const auto first  = edge == BlurEdge::CLAMP ? pixels.front() : 0;
        const auto last   = edge == BlurEdge::CLAMP ? pixels.back() : 0;
        if (padded) {
            auto* dst = padded + row * pitch;
            std::fill_n(dst, radius, first);
            std::copy(pixels.begin(), pixels.end(), dst + radius);
            std::fill_n(dst + radius + width, radius, last);
        }
        if (edge == BlurEdge::CLAMP) {
            for (std::size_t i = 0; i < radius; ++i) {
                vst1q_f32(band + i * channels + row * 4, Expand(first));
                vst1q_f32(band + (radius + width + i) * channels + row * 4, Expand(last));
            }
        }
    }
    for (std::size_t base = 0; base < width; base += kColumns) {
        const auto end = std::min(width, base + kColumns);
        for (int row = 0; row < rows; ++row) {
            const auto* src = input.data() + (y + row) * width;
            auto*       dst = band + radius * channels + row * 4;
            for (auto x = base; x < end; ++x) {
                vst1q_f32(dst + x * channels, Expand(src[x]));
            }
        }
    }
}

/**
 * @brief Rounds the matrix prediction and resolves uncertain channels in original tap order.
 * @param high Integer channel sums from the upper coefficient digits.
 * @param low Channel sums from the lower coefficient digits.
 * @param source First sample in the interleaved band for this pixel.
 * @param stride Channel distance between consecutive taps.
 * @param weights Original double coefficients.
 * @param error Absolute bound for single-precision dot-product error.
 * @return Packed pixel identical to the ordered double convolution.
 */
std::uint32_t Pack(
    float32x4_t             high,
    float32x4_t             low,
    const float*            source,
    int                     stride,
    std::span<const double> weights,
    unsigned                error) noexcept {
    const auto sum24    = vaddq_u32(vshlq_n_u32(vcvtq_u32_f32(high), 8), vcvtq_u32_f32(low));
    const auto fraction = vandq_u32(sum24, vdupq_n_u32(0xffffff));
    const auto distance = vabdq_u32(fraction, vdupq_n_u32(0x800000));
    auto       rounded  = vrshrq_n_u32(sum24, 24);
    if (vminvq_u32(distance) <= error) {
        for (int c = 0; c < 4; ++c) {
            if (distance[c] <= error) {
                double sum = 0;
                for (std::size_t tap = 0; tap < weights.size(); ++tap) {
                    sum += source[tap * stride + c] * weights[tap];
                }
                rounded[c] = static_cast<unsigned>(sum + 0.5);
            }
        }
    }
    return vget_lane_u32(
        vreinterpret_u32_u8(vmovn_u16(vcombine_u16(vmovn_u32(rounded), vdup_n_u16(0)))), 0);
}

/**
 * @brief Resolves a byte whose matrix estimate crosses a rounding boundary.
 * @param source Padded, contiguous native pixel window.
 * @param channel Byte index in native order.
 * @param weights Original normalized kernel.
 * @return Byte rounded as in the ordered binary64 convolution.
 */
unsigned RefineChannel(
    const std::uint32_t*    source,
    unsigned                channel,
    std::span<const double> weights) noexcept {
    const auto  shift = vdupq_n_s32(-static_cast<int>(8 * channel));
    auto        even  = vdupq_n_f64(0);
    auto        odd   = even;
    std::size_t i     = 0;
    for (; i + 4 <= weights.size(); i += 4) {
        const auto bytes = vandq_u32(vshlq_u32(vld1q_u32(source + i), shift), vdupq_n_u32(255));
        even             = vfmaq_f64(
            even, vcvtq_f64_u64(vmovl_u32(vget_low_u32(bytes))), vld1q_f64(weights.data() + i));
        odd =
            vfmaq_f64(odd, vcvtq_f64_u64(vmovl_high_u32(bytes)), vld1q_f64(weights.data() + i + 2));
    }
    double sum = vaddvq_f64(vaddq_f64(even, odd));
    for (; i < weights.size(); ++i) {
        sum += ((source[i] >> (8 * channel)) & 255) * weights[i];
    }

    /*
     * Both summation orders have error below 255 * 1538 * 2^-51 for the
     * longest supported kernel. Only a crossing of a half-integer matters.
     */
    if (std::abs(sum - (std::floor(sum) + 0.5)) < 1e-9) {
        sum = 0;
        for (std::size_t tap = 0; tap < weights.size(); ++tap) {
            sum += ((source[tap] >> (8 * channel)) & 255) * weights[tap];
        }
    }
    return static_cast<unsigned>(sum + 0.5);
}

/**
 * @brief Prepares shifted anchor kernels, cutoff strips and per-column rounding error bounds.
 * @param weights Original normalized coefficients.
 * @param inner Three integer digits per coefficient and interpolation anchor.
 * @param outer Original left and right cutoff strips for each output position.
 * @param factors Lagrange coefficients of the five anchors at each output position.
 * @param error Absolute bound in byte units for each reconstructed output position.
 */
void PrepareWideKernel(
    std::span<const double> weights,
    float*                  inner,
    float*                  outer,
    InterpolationFactors&   factors,
    ColumnErrors&           error) noexcept {
    const int length     = static_cast<int>(weights.size());
    const int interior   = length - kEdgeWidth;
    const int groupDepth = interior + (kTiles - 1) * kColumns;
    std::fill_n(inner, kDigitRows * groupDepth, 0.0f);
    std::array<double, kAnchors> anchorError{};

    /*
     * Split each Q32 coefficient into 16, 5 and 11 bits. Both upper dot
     * products are exact binary32 integers for at most 1537 byte samples.
     * Bound quantization and the remaining low-digit sum independently.
     */
    for (int j = 0; j < kAnchors; ++j) {
        double lowSum = 0.0;
        for (int i = 0; i < interior; ++i) {
            const double scaled = weights[kEdgeWidth - kNodes[j] + i] * 0x1p32;
            const auto   code   = static_cast<std::uint32_t>(scaled + 0.5);
            for (int tileIndex = 0; tileIndex < kTiles; ++tileIndex) {
                auto* digits =
                    inner + 3 * (tileIndex * kAnchors + j) * groupDepth + tileIndex * kColumns + i;
                digits[0]              = static_cast<float>(code >> 16);
                digits[groupDepth]     = static_cast<float>((code >> 11) & 31);
                digits[2 * groupDepth] = static_cast<float>(code & 2047);
            }
            lowSum += code & 2047;
        }
        anchorError[j] = 255.0 * (0.5 * interior + lowSum * interior * 0x1p-23) * 0x1p-32;
    }
    for (int x = 0; x < kColumns; ++x) {
        auto*  row      = outer + x * 2 * kEdgeWidth;
        double edgeMass = 0;
        for (int i = 0; i < kEdgeWidth; ++i) {
            row[i]              = i < x ? 0 : weights[i - x];
            row[kEdgeWidth + i] = i < x ? weights[length + i - x] : 0;
            edgeMass += row[i] + row[kEdgeWidth + i];
        }
        double anchorBound = 0.0, factorMagnitude = 0.0;
        for (int j = 0; j < kAnchors; ++j) {
            double factor = 1;
            for (int k = 0; k < kAnchors; ++k) {
                if (k != j) {
                    factor *= double(x - kNodes[k]) / (kNodes[j] - kNodes[k]);
                }
            }
            factors[x][j] = static_cast<float>(factor);
            anchorBound += std::abs(factors[x][j]) * anchorError[j];
            factorMagnitude += std::abs(factors[x][j]);
        }

        /*
         * Measure the residual of every reconstructed weight. Since input channels
         * are in [0,255], the larger one-sided residual sum bounds any input.
         */
        double positiveResidual = 0, negativeResidual = 0;
        for (int i = 0; i < interior; ++i) {
            double approximation = 0;
            for (int j = 0; j < kAnchors; ++j) {
                approximation += factors[x][j] * weights[kEdgeWidth - kNodes[j] + i];
            }
            const double diff = approximation - weights[kEdgeWidth + i - x];
            positiveResidual += std::max(0., diff);
            negativeResidual += std::max(0., -diff);
        }

        /*
         * Include coefficient conversion and summation in both edge strips, digit
         * reconstruction, and one FMA per interpolation node. The factor exceeds
         * binary32 unit roundoff by more than the growth over these 62 terms.
         */
        error[x] = static_cast<float>(
            255 * std::max(positiveResidual, negativeResidual) + anchorBound +
            256 * 0x1.01p-24 *
                (edgeMass * (2 * kEdgeWidth + 3) + 2 * factorMagnitude +
                 (edgeMass + factorMagnitude) * kAnchors) +
            1e-7);
    }
}

/**
 * @brief Multiplies shifted kernel rows by a sample-major band and overwrites the output tile.
 * @param rows Number of kernel rows.
 * @param channels Number of active interleaved channels per sample.
 * @param depth Sample positions contributing to the product.
 * @param kernel First participating weight.
 * @param pitch Distance in weights between kernel rows.
 * @param source First participating sample across all channels.
 * @param output Contiguous result with one row per kernel.
 */
void MultiplyTile(
    int          rows,
    int          channels,
    int          depth,
    const float* kernel,
    int          pitch,
    const float* source,
    float*       output) noexcept API_AVAILABLE(macos(15.0), ios(18.0)) {
    cblas_sgemm(
        CblasRowMajor,
        CblasNoTrans,
        CblasNoTrans,
        rows,
        channels,
        depth,
        1,
        kernel,
        pitch,
        source,
        channels,
        0,
        output,
        channels);
}

/**
 * @brief Combines both finite-kernel cutoff strips, omitting transparent samples outside the
 * raster.
 * @param leftActive Whether the left strip can contain nonzero samples.
 * @param rightActive Whether the right strip can contain nonzero samples.
 * @param src The left strip of the expanded input band.
 * @param length Distance to the right strip in sample positions.
 * @param channels Number of active interleaved channels.
 * @param outer Dense matrix containing both strips of kernel coefficients.
 * @param tile Scratch for gathering two disjoint strips.
 * @param result One output tile's edge contributions.
 */
void FilterCutoffs(
    bool         leftActive,
    bool         rightActive,
    const float* src,
    int          length,
    int          channels,
    const float* outer,
    float*       tile,
    float*       result) noexcept API_AVAILABLE(macos(15.0), ios(18.0)) {
    if (leftActive && rightActive) {
        std::copy_n(src, kEdgeWidth * channels, tile);
        std::copy_n(src + length * channels, kEdgeWidth * channels, tile + kEdgeWidth * channels);
        MultiplyTile(kColumns, channels, 2 * kEdgeWidth, outer, 2 * kEdgeWidth, tile, result);
    } else if (leftActive || rightActive) {
        MultiplyTile(
            kColumns,
            channels,
            kEdgeWidth,
            leftActive ? outer : outer + kEdgeWidth,
            2 * kEdgeWidth,
            leftActive ? src : src + length * channels,
            result);
    } else {
        std::fill_n(result, kColumns * channels, 0.0f);
    }
}

/**
 * @brief Interpolates only the smooth shared interior and refines uncertain rounded channels.
 * @param input Source native pixels.
 * @param output Destination native pixels.
 * @param width Pixels per input row.
 * @param weights Original normalized binary64 coefficients.
 * @param edge Extension of the source beyond the row.
 * @param transpose Whether to write in column order.
 * @param scratch Reusable expanded samples and coefficient tiles.
 * @param padded Reusable packed rows for exact refinement.
 * @return Whether single-threaded filtering was available.
 */
bool FilterWide(
    std::span<const std::uint32_t> input,
    std::span<std::uint32_t>       output,
    std::size_t                    width,
    std::span<const double>        weights,
    BlurEdge                       edge,
    bool                           transpose,
    std::vector<float>&            scratch,
    std::vector<std::uint32_t>&    padded) API_AVAILABLE(macos(15.0), ios(18.0)) {
    const int  length     = static_cast<int>(weights.size());
    const int  interior   = length - kEdgeWidth;
    const auto radius     = weights.size() / 2;
    const auto pitch      = width + 2 * radius;
    const auto height     = input.size() / width;
    const int  groupDepth = interior + (kTiles - 1) * kColumns;
    const auto matrixSize = kDigitRows * groupDepth;
    /*
     * Both axes overwrite their active regions. Retain the larger size so a
     * rectangular raster does not zero-initialize the longer band every frame.
     */
    const auto required = matrixSize + kColumns * 2 * kEdgeWidth + pitch * kChannels +
                          (2 * kEdgeWidth + kDigitRows + kColumns) * kChannels;
    scratch.resize(std::max(scratch.size(), required));
    padded.resize(std::max(padded.size(), pitch * kRows));
    float*               inner   = scratch.data();
    float*               outer   = inner + matrixSize;
    float*               band    = outer + kColumns * 2 * kEdgeWidth;
    float*               tile    = band + pitch * kChannels;
    float*               moments = tile + 2 * kEdgeWidth * kChannels;
    float*               result  = moments + kDigitRows * kChannels;
    ColumnErrors         error{};
    InterpolationFactors factors{};
    PrepareWideKernel(weights, inner, outer, factors, error);

    const auto previous = BLASGetThreading();
    if (BLASSetThreading(BLAS_THREADING_SINGLE_THREADED) != 0) {
        return false;
    }
    for (std::size_t y = 0; y < height; y += kRows) {
        const int rows = std::min<std::size_t>(height - y, kRows), channels = 4 * rows;
        PackBand(input, width, y, rows, radius, edge, band, padded.data());
        for (std::size_t group = 0; group < width; group += kTiles * kColumns) {
            const auto active = static_cast<int>(
                std::min<std::size_t>(kTiles, (width - group + kColumns - 1) / kColumns));

            /*
             * Shift a partial last group back inside the padded band. Only the
             * still-unwritten suffix is emitted, including for in-place passes.
             */
            const auto base  = std::min(group, width - active * kColumns);
            const int  taps  = interior + (active - 1) * kColumns;
            const auto start = base + kEdgeWidth;
            const int  skip  = edge == BlurEdge::TRANSPARENT && start < radius
                                   ? std::min<std::size_t>(radius - start, taps)
                                   : 0;
            const int  end   = edge == BlurEdge::TRANSPARENT
                                   ? std::min<std::size_t>(taps, radius + width - start)
                                   : taps;
            MultiplyTile(
                3 * kAnchors * active,
                channels,
                end - skip,
                inner + skip,
                groupDepth,
                band + (start + skip) * channels,
                moments);
            for (int tileIndex = 0; tileIndex < active; ++tileIndex) {
                const auto  x           = base + tileIndex * kColumns;
                const auto* src         = band + x * channels;
                auto*       sums        = moments + 3 * tileIndex * kAnchors * channels;
                const bool  leftActive  = edge == BlurEdge::CLAMP || x + kEdgeWidth > radius;
                const bool  rightActive = edge == BlurEdge::CLAMP || x + length < radius + width;
                FilterCutoffs(leftActive, rightActive, src, length, channels, outer, tile, result);
                for (int j = 0; j < kAnchors; ++j) {
                    for (int c = 0; c < channels; ++c) {
                        sums[j * channels + c] = sums[(3 * j) * channels + c] * 0x1p-16f +
                                                 (sums[(3 * j + 1) * channels + c] * 0x1p-21f +
                                                  sums[(3 * j + 2) * channels + c] * 0x1p-32f);
                    }
                }
                for (int i = static_cast<int>(group > x ? group - x : 0); i < kColumns; ++i) {
                    for (int row = 0; row < rows; ++row) {
                        auto v = vld1q_f32(result + i * channels + row * 4);
                        for (int j = 0; j < kAnchors; ++j) {
                            v = vfmaq_n_f32(
                                v, vld1q_f32(sums + j * channels + row * 4), factors[i][j]);
                        }
                        const auto middle = vaddq_f32(vrndmq_f32(v), vdupq_n_f32(0.5f));
                        const auto gap    = vabdq_f32(v, middle);
                        auto       packed = vcvtq_u32_f32(vaddq_f32(v, vdupq_n_f32(0.5f)));
                        if (vminvq_f32(gap) <= error[i]) {
                            for (int c = 0; c < 4; ++c) {
                                if (gap[c] <= error[i]) {
                                    packed[c] = RefineChannel(
                                        padded.data() + row * pitch + x + i, c, weights);
                                }
                            }
                        }
                        output[transpose ? (x + i) * height + y + row : (y + row) * width + x + i] =
                            vget_lane_u32(
                                vreinterpret_u32_u8(
                                    vmovn_u16(vcombine_u16(vmovn_u32(packed), vdup_n_u16(0)))),
                                0);
                    }
                }
            }
        }
    }
    BLASSetThreading(previous);
    return true;
}

}
}
#endif

namespace XOS::Picasso::Detail {

/**
 * @brief Reuses each source sample for a tile of neighboring output pixels and scanlines.
 * @param input Native source pixels.
 * @param output Destination pixels.
 * @param width Input row width.
 * @param weights Original Gaussian coefficients.
 * @param edge Extension at both ends of each row.
 * @param transpose Whether to write a transposed result.
 * @param scratch Caller-owned temporary matrix and band storage.
 * @param padded Packed wide-kernel rows retained for uncertain channels.
 * @return Whether the complete pass was evaluated.
 */
bool TryGaussianMatrix(
    std::span<const std::uint32_t> input,
    std::span<std::uint32_t>       output,
    std::size_t                    width,
    std::span<const double>        weights,
    BlurEdge                       edge,
    bool                           transpose,
    std::vector<float>&            scratch,
    std::vector<std::uint32_t>&    padded) {
#if defined(__MAC_15_0) || defined(__IPHONE_18_0)
    if (__builtin_available(macOS 15.0, iOS 18.0, *)) {
        const auto height = input.size() / width;
        const auto radius = weights.size() / 2;

        /*
         * Limit additional band storage for extremely long, thin rasters; the
         * existing scanline implementation needs only one padded source row.
         */
        if (width < kColumns || width > 65536 || height < kRows || radius < 12) {
            return false;
        }
        if (radius >= 120 && width >= kTiles * kColumns) {
            return FilterWide(input, output, width, weights, edge, transpose, scratch, padded);
        }
        const int  depth      = static_cast<int>(weights.size()) + kColumns - 1;
        const auto pitch      = width + 2 * radius;
        const auto matrixSize = 2 * kColumns * depth;
        const auto required   = matrixSize + pitch * kChannels + 2 * kColumns * kChannels;
        scratch.resize(std::max(scratch.size(), required));
        float* matrix = scratch.data();
        float* band   = matrix + matrixSize;
        float* result = band + pitch * kChannels;
        std::fill_n(matrix, matrixSize, 0.0f);
        double   positive = 0.0;
        double   negative = 0.0;
        unsigned lowSum   = 0;
        for (std::size_t tap = 0; tap < weights.size(); ++tap) {
            const double   scaled = weights[tap] * 0x1p24;
            const unsigned code   = static_cast<unsigned>(scaled + 0.5);
            positive += std::max(0.0, scaled - code);
            negative += std::max(0.0, code - scaled);
            lowSum += code & 255;
            for (int x = 0; x < kColumns; ++x) {
                matrix[(2 * x) * depth + x + tap]     = static_cast<float>(code >> 8);
                matrix[(2 * x + 1) * depth + x + tap] = static_cast<float>(code & 255);
            }
        }

        /*
         * The high dot product fits in the 24-bit integer significand of binary32.
         * The low dot is also exact up to 2^24. For longer kernels bound its positive
         * sum by gamma(n) times the largest possible input. One extra unit covers the
         * original binary64 sum and the evaluation of the coefficient error bound.
         */
        const double lo      = lowSum * 255.0;
        const double loError = lo <= 0x1p24 ? 0.0 : lo * weights.size() * 0x1p-23;
        const auto   error =
            static_cast<unsigned>(std::ceil(255 * std::max(positive, negative) + loError)) + 1;
        const auto threading = BLASGetThreading();
        if (BLASSetThreading(BLAS_THREADING_SINGLE_THREADED) != 0) {
            return false;
        }
        for (std::size_t y = 0; y < height; y += kRows) {
            const int rows     = static_cast<int>(std::min<std::size_t>(kRows, height - y));
            const int channels = rows * 4;
            PackBand(input, width, y, rows, radius, edge, band, nullptr);
            for (std::size_t x = 0; x < width; x += kColumns) {
                const auto columns = static_cast<int>(std::min<std::size_t>(kColumns, width - x));
                const int  taps    = static_cast<int>(weights.size()) + columns - 1;
                MultiplyTile(
                    2 * columns, channels, taps, matrix, depth, band + x * channels, result);
                for (int i = 0; i < columns; ++i) {
                    for (int row = 0; row < rows; ++row) {
                        const auto pixel = Pack(
                            vld1q_f32(result + 2 * i * channels + row * 4),
                            vld1q_f32(result + (2 * i + 1) * channels + row * 4),
                            band + (x + i) * channels + row * 4,
                            channels,
                            weights,
                            error);
                        const auto index =
                            transpose ? (x + i) * height + y + row : (y + row) * width + x + i;
                        output[index] = pixel;
                    }
                }
            }
        }
        BLASSetThreading(threading);
        return true;
    }
#endif
    return false;
}

}
