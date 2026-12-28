/**
 * @file tile-fft.cc
 * @brief Record batched complex transforms and their joint real and imaginary adjoints.
 */

#include "tile-fft.h"

#include "linear.h"
#include "tile-access.h"
#include "tile-view.h"
#include "../dispatch.h"
#include "../host-angle.h"
#include "../ir/recording.h"

#include <array>
#include <bit>
#include <numbers>
#include <numeric>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

static_assert(kGroupSize == 64);

/**
 * @brief Select a precomputed rotation by the low bits of a lane coordinate.
 * @param roots Destructive scratch containing one pair per possible position.
 * @param index Workgroup coordinate in the table.
 * @return Selected real and imaginary components.
 * @throws std::logic_error For an invalid recording.
 */
Vector2 Phase(std::span<Vector2> roots, Value index) {
    /*
     * Share each decision across both components and retain the unpaired
     * suffix when a direct transform has an odd number of bins.
     */
    for (unsigned step = 1; step < roots.size(); step *= 2) {
        const auto low = (index & UInt(step)) < UInt(1);
        for (unsigned i = 0; i + step < roots.size(); i += 2 * step) {
            const auto other = roots[i + step];
            roots[i] = {Select(low, roots[i].x_, other.x_), Select(low, roots[i].y_, other.y_)};
        }
    }
    return roots.front();
}

/**
 * @brief Rotate an odd sample with the sequential CPU butterfly coefficients.
 * @param odd Complex sample in the upper half of a butterfly.
 * @param lane Lane within the workgroup.
 * @param stride Half the transform length at this stage.
 * @param turn Signed full rotation in radians.
 * @return Complex term added to or subtracted from the even sample.
 * @throws std::logic_error For an invalid graph operand.
 */
Vector2 Butterfly(const Vector2& odd, Value lane, unsigned stride, float turn) {
    /*
     * Evaluate the recurrence once during recording. Each product must
     * round to binary32 before addition, even on hosts that contract FMA.
     */
    const auto [c, s] = Detail::HostAngle(turn / static_cast<float>(2 * stride));
    float                               real = 1, imag = 0;
    std::array<Vector2, kGroupSize / 2> roots{};
    for (unsigned i = 0; i < stride; ++i) {
        roots[i]                = {Constant(real), Constant(imag)};
        const volatile float rc = real * c, is = imag * s, rs = real * s, ic = imag * c;
        real = rc - is;
        imag = rs + ic;
    }
    const auto w = Phase(std::span(roots).first(stride), lane);
    return {w.x_ * odd.x_ - w.y_ * odd.y_, w.x_ * odd.y_ + w.y_ * odd.x_};
}

/**
 * @brief Transform all power-of-two rows in parallel.
 * @param input Snapshot of both input planes.
 * @param width Number of complex samples per row.
 * @param turn Signed full rotation in radians.
 * @return One unscaled bin per participating lane.
 * @throws std::logic_error For divergent exchanges or invalid operands.
 */
Vector2 RadixTwo(const Vector2& input, unsigned width, float turn) {
    /*
     * Reverse the six lane bits, then discard the bits belonging to
     * preceding dimensions. The row prefix must stay unchanged.
     */
    const auto lane    = TileLane();
    const auto pairs   = ((lane & UInt(0x15)) << UInt(1)) | ((lane >> UInt(1)) & UInt(0x15));
    const auto reverse = ((pairs & UInt(3)) << UInt(4)) | (pairs & UInt(12)) | (pairs >> UInt(4));
    const auto source =
        (lane & UInt(kGroupSize - width)) | (reverse >> UInt(6 - std::countr_zero(width)));
    Vector2 current{TileExtract(input.x_, source), TileExtract(input.y_, source)};

    /*
     * Partner exchanges never cross row boundaries. Keep the CPU order of
     * the real and imaginary products, including rotations through zero.
     */
    for (unsigned stride = 1; stride < width; stride *= 2) {
        const auto    peer = lane ^ UInt(stride);
        const auto    low  = (lane & UInt(stride)) < UInt(1);
        const Vector2 other{TileExtract(current.x_, peer), TileExtract(current.y_, peer)};
        const Vector2 even{Select(low, current.x_, other.x_), Select(low, current.y_, other.y_)};
        const Vector2 odd{Select(low, other.x_, current.x_), Select(low, other.y_, current.y_)};
        const auto    term = Butterfly(odd, lane, stride, turn);
        current            = {
            Select(low, even.x_ + term.x_, even.x_ - term.x_),
            Select(low, even.y_ + term.y_, even.y_ - term.y_)};
    }
    return current;
}

/**
 * @brief Accumulate non-power-of-two rows in increasing input order.
 * @param input Real and imaginary samples in row-major order.
 * @param width Length of each row.
 * @param turn Signed full rotation in radians.
 * @return Unnormalized complex sum for this lane.
 * @throws std::logic_error For invalid graph operands.
 */
Vector2 Direct(const Vector2& input, unsigned width, float turn) {
    /*
     * The CPU path rounds base*k before multiplying by j. Reducing k*j
     * modulo width would change phase rounding, especially near the axes.
     */
    const auto base = turn / static_cast<float>(width);
    const auto lane = TileLane();
    const auto bin  = lane % UInt(width);
    const auto row  = lane - bin;
    Vector2    result{Constant(0), Constant(0)};
    for (unsigned j = 0; j < width; ++j) {
        std::array<Vector2, kGroupSize> roots{};
        for (unsigned k = 0; k < width; ++k) {
            const auto [c, s] =
                Detail::HostAngle(base * static_cast<float>(k) * static_cast<float>(j));
            roots[k] = {Constant(c), Constant(s)};
        }
        const auto w      = Phase(std::span(roots).first(width), bin);
        const auto source = row + UInt(j);
        const auto x      = TileExtract(input.x_, source);
        const auto y      = TileExtract(input.y_, source);
        result            = {result.x_ + (w.x_ * x - w.y_ * y), result.y_ + (w.x_ * y + w.y_ * x)};
    }
    return result;
}

/**
 * @brief Record a transform and its opposite-sign reverse rule.
 * @param input Snapshot of the distributed real and imaginary planes.
 * @param width Size of the innermost dimension.
 * @param count Total number of valid lanes across rows.
 * @param inverse Use a positive phase.
 * @return Contiguous pair of scalar result handles.
 * @throws std::logic_error For invalid operands or nonuniform participation.
 */
Vector2 Transform(const Vector2& input, unsigned width, unsigned count, bool inverse) {
    /*
     * Consume both cotangents in one pass. Separate real and imaginary
     * pullbacks would sum two rounded transforms and lose low bits.
     */
    const auto turn = (inverse ? 2.0f : -2.0f) * std::numbers::pi_v<float>;
    const auto bins =
        std::has_single_bit(width) ? RadixTwo(input, width, turn) : Direct(input, width, turn);
    const auto active = TileLane() < UInt(count);
    const auto zero   = Constant(0);
    const auto result = Vec({Select(active, bins.x_, zero), Select(active, bins.y_, zero)});
    const auto pair   = Detail::Recording::Current().WithPullbacks(
        std::array{input.x_, input.y_}, result, [=](Value seed) {
            const auto grad = Transform({seed[0], seed[1]}, width, count, !inverse);
            return std::vector<Value>{grad.x_, grad.y_};
        });
    return {pair[0], pair[1]};
}

/**
 * @brief Validate the planes and preserve the logical batch dimensions.
 * @param value Register pair or equally shaped real and imaginary tiles.
 * @param inverse Select the inverse direction.
 * @return Independent transformed planes in the original representation.
 * @throws std::logic_error For mismatched shapes, invalid precision or exhausted storage.
 */
Vector2 Spectrum(const Vector2& value, bool inverse) {
    /*
     * Register pairs retain the original single-row API. Shared inputs
     * carry a final transform dimension after one or more batch axes.
     */
    const bool shared = Detail::IsTile(value.x_);
    const auto shape  = TileShapeOf(value.x_);
    if (shared != Detail::IsTile(value.y_) || shape != TileShapeOf(value.y_) ||
        (shared && shape.size() < 2)) {
        throw std::invalid_argument("Expected two matching complex FFT planes with a batch axis");
    }
    const auto count = std::accumulate(shape.begin(), shape.end(), 1u, std::multiplies<>());
    const auto bins  = Transform({Tile(value.x_), Tile(value.y_)}, shape.back(), count, inverse);
    if (!shared) {
        return bins;
    }
    return {TileFromLanes(shape, bins.x_), TileFromLanes(shape, bins.y_)};
}

}  // namespace

/**
 * @brief Compute a forward complex FFT with a negative exponential.
 * @param value Real and imaginary components of this lane's sample.
 * @return Unscaled frequency bin in natural order.
 * @throws std::logic_error For invalid shapes, divergent participation or non-f32 components.
 */
Vector2 TileFft(const Vector2& value) {
    return Spectrum(value, false);
}

/**
 * @brief Compute the inverse complex FFT with a positive exponential.
 * @param value Real and imaginary components of this lane's frequency bin.
 * @return Unscaled sample in natural order.
 * @throws std::logic_error For invalid shapes, divergent participation or non-f32 components.
 */
Vector2 TileIfft(const Vector2& value) {
    return Spectrum(value, true);
}

}  // namespace XOS::Parallix
