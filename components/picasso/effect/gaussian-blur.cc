/**
 * @file gaussian-blur.cc
 * @brief Exact and sliding-box Gaussian filtering of premultiplied image pixels.
 */

#include "gaussian-blur.h"
#include "../core/failure.h"
#include "../opt/gaussian-row.h"
#include "../opt/transpose.h"

#if defined(XOS_PICASSO_GAUSSIAN_MATRIX)
#include "../opt/gaussian-matrix.h"
#endif

#include "box-blur-row.h"
#include "box-kernel.h"
#include "blur-workspace.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <vector>

#if defined(XOS_PICASSO_PARALLEL_BLUR)
#include <exception>
#include <thread>
#endif

namespace XOS::Picasso::Detail {

#if !(defined(XOS_PICASSO_BLUR_NEON) && (defined(__ARM_NEON) || defined(__ARM_NEON__)))
/**
 * @brief Maintains a moving per-channel sum and rounds the normalized output.
 * @param source Padded source row.
 * @param destination Output for complete windows only, with both halos removed.
 * @param radius Half width of the box.
 */
void BoxBlurRow(
    std::span<const std::uint32_t> source,
    std::span<std::uint32_t>       destination,
    int                            radius) noexcept {
    const auto              divisor = static_cast<unsigned>(2 * radius + 1);
    std::array<unsigned, 4> sums{};

    /**
     * @brief Moves the box sum by adding and removing packed channel values.
     * @details Add the entering pixel and subtract the leaving pixel from each lane.
     */
    const auto update = [&sums](std::uint32_t entering, std::uint32_t leaving) {
        for (unsigned channel = 0; channel < sums.size(); ++channel) {
            const unsigned shift = channel * 8;
            sums[channel] += (entering >> shift) & 255;
            sums[channel] -= (leaving >> shift) & 255;
        }
    };

    /*
     * The caller supplied both halos. Prime all but the final tap so every
     * iteration can exchange one pair of endpoints without boundary tests.
     */
    for (unsigned index = 0; index + 1 < divisor; ++index) {
        update(source[index], 0);
    }
    for (std::size_t index = 0; index < destination.size(); ++index) {
        update(source[index + divisor - 1], 0);
        std::uint32_t pixel = 0;
        for (unsigned channel = 0; channel < sums.size(); ++channel) {
            pixel |= ((sums[channel] + radius) / divisor) << (channel * 8);
        }
        destination[index] = pixel;
        update(0, source[index]);
    }
}
#endif

/**
 * @brief Computes symmetric box radii whose variances approximate the chosen Gaussian.
 * @param sigma Standard deviation in pixels, zero for an inactive axis.
 * @return Three radii, all zero for the inactive axis.
 */
std::array<int, 3> BoxKernel::Radii(double sigma) noexcept {
    const auto   target = static_cast<int>(std::sqrt(4.0 * sigma * sigma + 1.0));
    const int    lower  = (target % 2 == 0) ? target - 1 : target;
    const double switches =
        (12.0 * sigma * sigma - 3.0 * lower * lower - 12.0 * lower - 9.0) / (-4.0 * lower - 4.0);
    const int narrow = std::clamp(static_cast<int>(std::lround(switches)), 0, 3);
    return {
        (lower - 1) / 2 + (narrow == 0),
        (lower - 1) / 2 + (narrow <= 1),
        (lower - 1) / 2 + (narrow <= 2)};
}

/**
 * @brief Match each device axis to the CPU filter selection and validate its support.
 * @param blur Optional borrowed filter examined during submission.
 * @param limit Maximum per-side tile halo in pixels.
 * @return The matched integer plan or an empty result for software filtering.
 */
std::optional<BoxKernel> BoxKernel::ForBlur(const GaussianBlur* blur, int limit) noexcept {
    if (!blur) {
        return std::nullopt;
    }

    /*
     * An axis consumes the sum of all three radii from its input halo.
     */
    const auto [x, y]  = blur->PixelSupport();
    const int capacity = blur->quality_ == BlurQuality::EXACT ? limit : limit + limit / 2;
    if (std::max(x, y) > capacity || (x == 0 && y == 0)) {
        return std::nullopt;
    }
    /*
     * Small sigmas and exact quality use normalized direct taps independently
     * on each axis. Keep the support sum available to backdrop crop calculations.
     */
    const auto horizontal = BlurAxis::Resolve(blur->sigma_x_, blur->quality_);
    const auto vertical   = BlurAxis::Resolve(blur->sigma_y_, blur->quality_);
    return BoxKernel{
        horizontal ? std::array<int, 3>{x, 0, 0}
           : Radii(blur->sigma_x_),
        vertical ? std::array<int, 3>{y, 0, 0}
           : Radii(blur->sigma_y_),
        blur->edge_ == BlurEdge::CLAMP,
        {horizontal, vertical}
    };
}

}

namespace XOS::Picasso {

/**
 * @brief Builds a normalized, discrete Gaussian kernel.
 * @param sigma Positive standard deviation in pixels.
 * @param weights Reused output storage from negative radius through positive radius.
 * @throws std::bad_alloc On coefficient allocation failure.
 */
void Detail::BoxKernel::MakeWeights(double sigma, std::vector<double>& weights) {
    const auto radius = static_cast<int>(std::ceil(3.0 * sigma));
    weights.resize(2 * radius + 1);
    double sum = 0.0;
    for (int index = -radius; index <= radius; ++index) {
        const double distance   = index / sigma;
        const double weight     = std::exp(-0.5 * distance * distance);
        weights[index + radius] = weight;
        sum += weight;
    }
    for (double& weight : weights) {
        weight /= sum;
    }
}

namespace {

/**
 * @brief Extends a scanline according to the requested blur edge mode.
 * @param input One nonempty image row.
 * @param padded Destination with room for the source and equal margins.
 * @param padding Margin width in pixels.
 * @param edge Edge behavior.
 */
void Pad(
    std::span<const std::uint32_t> input,
    std::span<std::uint32_t>       padded,
    std::size_t                    padding,
    BlurEdge                       edge) {
    std::ranges::fill(padded.first(padding), edge == BlurEdge::CLAMP ? input.front() : 0);
    std::ranges::copy(input, padded.begin() + padding);
    std::ranges::fill(padded.last(padding), edge == BlurEdge::CLAMP ? input.back() : 0);
}

/**
 * @brief Evaluate three short box filters with one integer normalization.
 * @tparam Window Base width of four, five or six pixels.
 * @param source Padded input, including a complete halo on each side.
 * @param output Disjoint row of normalized premultiplied pixels.
 */
template <unsigned Window>
void ConvolveBoxes(
    std::span<const std::uint32_t> source,
    std::span<std::uint32_t>       output) noexcept {
    constexpr Detail::BlurAxis kAxis{0, Window};
    constexpr auto             kRadius  = kAxis.Radius();
    constexpr auto             kDivisor = kAxis.Divisor();
    constexpr auto             kCounts  = kAxis.Counts();
    /*
     * For divisors 80, 125 and 252, the rounded 32-bit reciprocal is
     * slightly below the exact value. Rounding half ties down reproduces
     * that normalizer without a wide multiply per channel.
     */
    constexpr unsigned kBias = (kDivisor - 1) / 2;
    static_assert(kDivisor * 255 + kBias <= 65535);

    /*
     * Two packed channel pairs stay independent even after adding the
     * rounding bias. Compile-time taps remove the per-pixel box divisions.
     */
    constexpr unsigned kPair = 0x00ff00ffu;
    for (std::size_t x = 0; x < output.size(); ++x) {
        const auto* center = source.data() + x + kRadius;
        unsigned    rb     = (*center & kPair) * kCounts[0] + kBias * 0x10001u;
        unsigned    ag     = ((*center >> 8) & kPair) * kCounts[0] + kBias * 0x10001u;
        for (unsigned tap = 1; tap <= kRadius; ++tap) {
            const auto a = *(center - tap), b = center[tap];
            rb += ((a & kPair) + (b & kPair)) * kCounts[tap];
            ag += (((a >> 8) & kPair) + ((b >> 8) & kPair)) * kCounts[tap];
        }
        output[x] = (rb & 65535u) / kDivisor | (((ag & 65535u) / kDivisor) << 8) |
                    (((rb >> 16) / kDivisor) << 16) | (((ag >> 16) / kDivisor) << 24);
    }
}

/**
 * @brief Filters a row with a symmetric direct Gaussian kernel.
 * @param input Padded input containing a full kernel window for each output.
 * @param output Contiguous filtered output.
 * @param weights Normalized Gaussian kernel.
 */
void GaussianRow(
    std::span<const std::uint32_t> input,
    std::span<std::uint32_t>       output,
    std::span<const double>        weights) noexcept {
    for (std::size_t x = 0; x < output.size(); ++x) {
        output[x] = Detail::GaussianPixel(input.subspan(x, weights.size()), weights);
    }
}

#if defined(XOS_PICASSO_EXACT_BLUR_NEON)
/**
 * @brief Prepares fixed-point weights with a conservative bound on quantization error.
 * @param weights Normalized double-precision weights.
 * @param fixed Output weights, cleared if the fixed-point method is unsuitable.
 * @return Maximum accumulated channel error in units of 1/65536.
 */
unsigned PrepareFixedKernel(std::span<const double> weights, std::vector<std::uint16_t>& fixed) {
    constexpr double kScale = 65536.0;
    double           error  = 0.0;
    fixed.clear();
    fixed.reserve(weights.size());
    for (const double weight : weights) {
        const double scaled = weight * kScale;
        const auto   code   = static_cast<unsigned>(scaled + 0.5);
        if (code >= 65536) {
            fixed.clear();
            return 0;
        }
        fixed.push_back(static_cast<std::uint16_t>(code));
        error += std::abs(scaled - code);
    }

    /*
     * Each channel is at most 255. One additional fixed-point unit more
     * than covers double-precision summation error across the longest kernel.
     * Wide uncertainty would trigger too many scalar retries.
     */
    const auto bound = static_cast<unsigned>(std::ceil(255.0 * error)) + 1;
    if (bound > 8192) {
        fixed.clear();
    }
    return bound;
}
#endif

}

/**
 * @brief Filters horizontal rows without stride-dependent reads in the inner kernel.
 * @param input Source raster.
 * @param output Destination of equal size.
 * @param width Pixels per row.
 * @param sigma Standard deviation in pixels.
 * @param quality Gaussian or box filtering.
 * @param edge Edge extension.
 * @param transposeOutput Store filtered rows transposed in bounded bands for the next axis.
 */
void BlurWorkspace::FilterRows(
    std::span<const std::uint32_t> input,
    std::span<std::uint32_t>       output,
    std::size_t                    width,
    double                         sigma,
    BlurQuality                    quality,
    BlurEdge                       edge,
    bool                           transposeOutput) {
    const auto axis  = Detail::BlurAxis::Resolve(sigma, quality);
    const auto radii = axis ? std::array<int, 3>{} : Detail::BoxKernel::Radii(sigma);
    if (axis.sigma_ && (sigma != sigma_ || weights_.empty())) {
        sigma_ = -1;
        Detail::BoxKernel::MakeWeights(sigma, weights_);
#if defined(XOS_PICASSO_EXACT_BLUR_NEON)
        error_ = PrepareFixedKernel(weights_, fixed_);
#endif
        sigma_ = sigma;
    }
#if defined(XOS_PICASSO_GAUSSIAN_MATRIX)
    if (axis.sigma_ &&
        Detail::TryGaussianMatrix(
            input, output, width, weights_, edge, transposeOutput, matrix_scratch_, padded_)) {
        return;
    }
#endif
    const auto& weights = weights_;
    const auto  padding =
        static_cast<std::size_t>(axis ? axis.Radius() : radii[0] + radii[1] + radii[2]);
    const auto  rowCount = input.size() / width;
    std::size_t jobs     = 1;
#if defined(XOS_PICASSO_PARALLEL_BLUR)
    constexpr std::size_t kMaxWorkers = 4;
    /*
     * Large rasters provide enough independent, contiguous rows to offset
     * worker startup. Small UI effects stay on the requesting thread.
     */
    if (input.size() >= 256 * 1024 && rowCount >= 32 && (!axis.sigma_ || weights.size() >= 7)) {
        const auto hardware = std::thread::hardware_concurrency();
        jobs                = std::clamp(std::size_t(hardware), std::size_t(1), kMaxWorkers);
    }
#endif
    constexpr std::size_t kBandRows = 8;
    const auto            bandRows  = std::min(rowCount, kBandRows);
    bands_.resize(transposeOutput ? width * bandRows * jobs : 0);
    const auto rowLength = width + 2 * padding;
    padded_.resize(rowLength * jobs);
    boxes_.resize(!axis ? padded_.size() : 0);

    /**
     * @brief Processes one disjoint band with private padded and temporary scanlines.
     * @details The job index selects the band and its exclusive scratch region.
     */
    const auto process = [&](std::size_t job) noexcept {
        auto       local      = std::span(padded_).subspan(job * rowLength, rowLength);
        auto       temporary  = !axis ? std::span(boxes_).subspan(job * rowLength, rowLength)
                                      : std::span<std::uint32_t>{};
        const auto rowsPerJob = rowCount / jobs;
        const auto remainder  = rowCount % jobs;
        const auto first      = rowsPerJob * job + std::min(job, remainder);
        const auto last       = first + rowsPerJob + (job < remainder);
        /*
         * Padding by the sum of the box radii preserves contributions that
         * leave and reenter the image between the individual passes.
         */
        auto band      = transposeOutput
                             ? std::span(bands_).subspan(job * width * bandRows, width * bandRows)
                             : std::span<std::uint32_t>{};
        auto bandStart = first;
        for (auto y = first; y < last; ++y) {
            const auto offset = y * width;
            const auto row    = transposeOutput ? band.subspan((y - bandStart) * width, width)
                                                : output.subspan(offset, width);

            /*
             * Transposition stages output separately. Identical neighboring input
             * rows in the current tile can safely reuse the previous result.
             */
            if (transposeOutput && y > bandStart &&
                std::memcmp(
                    input.data() + offset,
                    input.data() + offset - width,
                    width * sizeof(std::uint32_t)) == 0) {
                std::copy_n(row.data() - width, width, row.data());
            } else if (axis.window_) {
                /*
                 * Use the complete input halo once for all three windows.
                 * The fixed widths keep every intermediate in two packed lanes.
                 */
                Pad(input.subspan(offset, width), local, padding, edge);
                if (axis.window_ == 4) {
                    ConvolveBoxes<4>(local, row);
                } else if (axis.window_ == 5) {
                    ConvolveBoxes<5>(local, row);
                } else {
                    ConvolveBoxes<6>(local, row);
                }
            } else if (!axis) {
                /*
                 * Each wide pass consumes only its own halo. Write the third
                 * average directly to the tile.
                 */
                Pad(input.subspan(offset, width), local, padding, edge);
                const auto firstPass  = temporary.first(rowLength - 2 * radii[0]);
                const auto secondPass = local.first(width + 2 * radii[2]);
                Detail::BoxBlurRow(local, firstPass, radii[0]);
                Detail::BoxBlurRow(firstPass, secondPass, radii[1]);
                Detail::BoxBlurRow(secondPass, row, radii[2]);
            } else {
                Pad(input.subspan(offset, width), local, padding, edge);
#if defined(XOS_PICASSO_EXACT_BLUR_NEON)
                if (!fixed_.empty()) {
                    Detail::GaussianRowNeon(local, row, weights, fixed_, error_);
                } else {
                    GaussianRow(local, row, weights);
                }
#else
                GaussianRow(local, row, weights);
#endif
            }
            if (transposeOutput && (y + 1 - bandStart == bandRows || y + 1 == last)) {
                Detail::TransposePixels(
                    band, width, output.subspan(bandStart), rowCount, width, y + 1 - bandStart);
                bandStart = y + 1;
            }
        }
    };

#if defined(XOS_PICASSO_PARALLEL_BLUR)
    std::array<std::thread, kMaxWorkers - 1> workers;
    std::size_t                              started = 0;
    try {
        for (; started + 1 < jobs; ++started) {
            workers[started] = std::thread(process, started);
        }
    } catch (const std::exception&) {
        /*
         * A host can reject thread creation under load. The unstarted bands
         * are still completed in order by the calling thread.
         */
    }
    for (auto job = started; job < jobs; ++job) {
        process(job);
    }
    for (std::size_t job = 0; job < started; ++job) {
        workers[job].join();
    }
#else
    process(0);
#endif
}

/**
 * @brief Creates an isotropic blur.
 * @param sigma Standard deviation in pixels.
 * @param quality Kernel selection.
 * @param edge Edge extension.
 */
GaussianBlur::GaussianBlur(double sigma, BlurQuality quality, BlurEdge edge)
    : GaussianBlur(sigma, sigma, quality, edge) {
}

/**
 * @brief Validates sigma and retains an independent blur width on each axis.
 * @param sigmaX Horizontal standard deviation in pixels.
 * @param sigmaY Vertical standard deviation in pixels.
 * @param quality Kernel selection.
 * @param edge Edge extension.
 */
GaussianBlur::GaussianBlur(double sigmaX, double sigmaY, BlurQuality quality, BlurEdge edge)
    : sigma_x_(sigmaX), sigma_y_(sigmaY), quality_(quality), edge_(edge) {
    if (!(sigmaX >= 0.0 && sigmaX <= 256.0 && sigmaY >= 0.0 && sigmaY <= 256.0)) {
        Detail::Fail<std::invalid_argument>("Picasso blur sigma must be between 0 and 256 pixels");
    }
}

/**
 * @brief Applies the separable filter, allocating work storage before modifying the output.
 * @param source Input pixels.
 * @param destination Destination of the same size, including a possible in-place draw.
 */
void GaussianBlur::Apply(const Image& source, Image& destination) const {
    BlurWorkspace workspace;
#if defined(XOS_PICASSO_COVERAGE_CACHE)
    if (ApplyVerified(source, destination, workspace)) {
        return;
    }
#endif
    Apply(source, destination, workspace);
}

/**
 * @brief Reuses intermediate images and padded rows while evaluating both axes.
 * @param source Input raster for this invocation.
 * @param destination Native target of equal dimensions.
 * @param workspace Scratch storage exclusively borrowed for this call.
 */
void GaussianBlur::Apply(const Image& source, Image& destination, BlurWorkspace& workspace) const {
    if (source.Width() != destination.Width() || source.Height() != destination.Height()) {
        Detail::Fail<std::invalid_argument>("Picasso blur source and destination sizes differ");
    }
    if (sigma_x_ == 0.0 && sigma_y_ == 0.0) {
        if (&source != &destination) {
            source.CopyTo(destination);
        }
        return;
    }
    if (source.StridePixels() != static_cast<std::size_t>(source.Width()) ||
        destination.StridePixels() != static_cast<std::size_t>(destination.Width())) {
        auto& packed = workspace.Packed(source.Width(), source.Height());
        source.CopyTo(packed);
        Apply(packed, packed, workspace);
        packed.CopyTo(destination);
        return;
    }
    const auto input  = source.Pixels();
    const auto output = destination.Pixels();
    if (input.empty()) {
        return;
    }

    /*
     * The output is written only after the filtering passes finish. A vertical
     * pass works on tiled transposed inputs so both blur axes use contiguous rows.
     */
    const auto width  = static_cast<std::size_t>(source.Width());
    const auto height = static_cast<std::size_t>(source.Height());
    if (sigma_y_ == 0.0) {
        const std::less<const std::uint32_t*> before;
        if (input.data() != output.data() && before(input.data(), output.data() + output.size()) &&
            before(output.data(), input.data() + input.size())) {
            auto& snapshot = workspace.Packed(source.Width(), source.Height());
            source.CopyTo(snapshot);
            workspace.FilterRows(snapshot.Pixels(), output, width, sigma_x_, quality_, edge_);
        } else {
            workspace.FilterRows(input, output, width, sigma_x_, quality_, edge_);
        }
        return;
    }
    /*
     * Stage the horizontal pass before writing the destination, including for
     * partially overlapping rasters. Both axes can now read contiguous scanlines.
     */
    if (!workspace.transposed_ || workspace.capacity_ < input.size()) {
        workspace.transposed_ = std::make_unique_for_overwrite<std::uint32_t[]>(input.size());
        workspace.capacity_   = input.size();
    }
    const std::span<std::uint32_t> transposed{workspace.transposed_.get(), input.size()};
    if (sigma_x_ == 0.0) {
        Detail::TransposePixels(input, width, transposed, height, width, height);
    } else {
        workspace.FilterRows(input, transposed, width, sigma_x_, quality_, edge_, true);
    }
    /*
     * Transpose each completed vertical tile while it is still hot. The
     * private intermediate never overlaps the final raster.
     */
    workspace.FilterRows(transposed, output, height, sigma_y_, quality_, edge_, true);
}

/**
 * @brief Allocates a destination and writes the filtered image into it.
 * @param source Input image.
 * @return Owned output at the original size.
 */
std::unique_ptr<Image> GaussianBlur::Apply(const Image& source) const {
    auto result = std::make_unique<Image>(source.Width(), source.Height());
    Apply(source, *result);
    return result;
}

/**
 * @brief Computes the margins needed for an equivalent cropped blur.
 * @return Horizontal and vertical support in pixels.
 */
std::pair<int, int> GaussianBlur::PixelSupport() const noexcept {
    /**
     * @brief Computes the exact support radius of one configured blur pass.
     * @details Map the axis sigma in pixels to the required input halo on each side.
     */
    const auto radius = [this](double sigma) {
        if (const auto axis = Detail::BlurAxis::Resolve(sigma, quality_)) {
            return static_cast<int>(axis.Radius());
        }
        const auto boxes = Detail::BoxKernel::Radii(sigma);
        return boxes[0] + boxes[1] + boxes[2];
    };
    return {radius(sigma_x_), radius(sigma_y_)};
}

}
