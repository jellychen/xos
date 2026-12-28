/**
 * @file random.cc
 * @brief Build reproducible per-lane PCG sampling expressions.
 */

#include "random.h"

#include "float64-access.h"
#include "scalar.h"
#include "tile.h"

#include "../ir/gaussian.h"
#include "../ir/recording.h"

#include <array>
#include <cmath>
#include <numbers>

namespace XOS::Parallix {

namespace {
/**
 * @brief Compute the 32-bit PCG permutation of Jarzynski and Olano (2020).
 * @param state Current word.
 * @return Next word using wrapping integer arithmetic.
 * @throws std::logic_error For a non-integer input or invalid scope.
 */
Value Permute(Value state) {
    /*
     * Warp uses the RXS-M-XS permutation as both state transition and output.
     */
    const auto advanced = state * UInt(747796405u) + UInt(2891336453u);
    const auto shift    = (advanced >> UInt(28)) + UInt(4);
    const auto mixed    = (advanced ^ (advanced >> shift)) * UInt(277803737u);
    return mixed ^ (mixed >> UInt(22));
}

/**
 * @brief Record both projections of a sampled direction.
 * @param angle Angle in radians.
 * @return Cosine and sine of the same draw.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Vector2 Circle(Value angle) {
    /*
     * Portable sampling uses the scalar approximations, while the host
     * reference combines sine and cosine in a single library call.
     */
    if (Detail::Recording::Current().Program().Math() == MathMode::PORTABLE) {
        return {Cos(angle), Sin(angle)};
    }
    const auto [cosine, sine] = Detail::AnglePair(angle);
    return {cosine, sine};
}

/**
 * @brief Sample Warp's ordered angular coordinates with an optional radial draw.
 * @param state Mutable PCG stream.
 * @param hemisphere Restrict the polar angle to the positive half-space.
 * @param solid Draw a volume radius after both angular samples.
 * @return Cartesian point with the same component operation order as Warp CPU.
 * @throws std::logic_error For invalid graph operands or recording scope.
 */
Vector3 PolarSample(Value state, bool hemisphere, bool solid) {
    /*
     * Reconstruct z through cosine even though the uniform draw supplied
     * cos(phi). Its rounded value also affects the transverse radius.
     */
    const auto u           = RandF(state);
    const auto phi         = Acos(1.0f - (hemisphere ? u : 2.0f * u));
    const auto angle       = RandF(state) * (2.0f * std::numbers::pi_v<float>);
    const auto [x, y]      = Circle(angle);
    const auto [z, radial] = Circle(phi);
    if (!solid) {
        return {x * radial, y * radial, z};
    }

    /*
     * Warp rounds the exponent to f32 and scales each azimuth component
     * before multiplication by the sine of the polar angle.
     */
    const auto radius = Pow(RandF(state), 1.0f / 3.0f);
    return {radius * x * radial, radius * y * radial, radius * z};
}
}

/**
 * @brief Initialize the stream for a single unsigned seed.
 * @param seed Unsigned seed word.
 * @return Mutable u32 local state.
 * @throws std::logic_error For invalid types or recording scope.
 */
Value RandInit(Value seed) {
    return Local(Permute(seed));
}

/**
 * @brief Initialize one stream per logical index.
 * @param seed Unsigned seed word.
 * @param offset Unsigned stream offset, usually Tid().
 * @return Mutable u32 local state.
 * @throws std::logic_error For invalid types or recording scope.
 */
Value RandInit(Value seed, Value offset) {
    return RandInit(seed + Permute(offset));
}

/**
 * @brief Advance the generator by one sample.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @return Unsigned word from the advanced state.
 * @throws std::logic_error For invalid types or recording scope.
 */
Value RandU(Value state) {
    const auto next = Permute(state.Get());
    state.Set(next);
    return next;
}

/**
 * @brief Sample a bounded unsigned interval.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @param low Inclusive lower bound.
 * @param high Exclusive upper bound greater than low.
 * @return Integer in the given interval.
 * @throws std::logic_error For invalid types or recording scope.
 */
Value RandU(Value state, Value low, Value high) {
    return low + RandU(state) % (high - low);
}

/**
 * @brief Sample a uniform f32 from the high 24 bits.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @return A value in [0, 1).
 * @throws std::logic_error For invalid types or recording scope.
 */
Value RandF(Value state) {
    return Float(RandU(state) >> UInt(8)) * 0x1p-24f;
}

/**
 * @brief Scale a uniform sample to the supplied interval.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @param low Lower endpoint.
 * @param high Upper endpoint.
 * @return Interpolated value.
 * @throws std::logic_error For invalid types or recording scope.
 */
Value RandF(Value state, Value low, Value high) {
    return low + (high - low) * RandF(state);
}

/**
 * @brief Sample a uniform signed integer.
 * @param state Mutable stream advanced once.
 * @return A signed integer represented as a two's complement u32 word.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value RandI(Value state) {
    return RandU(state);
}

/**
 * @brief Sample a bounded signed integer.
 * @param state Mutable stream advanced once.
 * @param low Inclusive lower endpoint.
 * @param high Exclusive upper endpoint greater than low.
 * @return A signed integer represented as a two's complement u32 word.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value RandI(Value state, Value low, Value high) {
    return RandU(state, low, high);
}

/**
 * @brief Sample a uniform signed integer per tile lane.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @return A signed integer represented as a two's complement u32 word.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value TileRandI(Value state) {
    /*
     * A 64-element tile maps one register to each of 64 logical lanes.
     * Derive a private stream so repeated calls keep the input unchanged.
     */
    Detail::Recording::Current().RequireGroup();
    const auto stream = RandInit(Detail::RandomState(state) + TileLane());
    return RandI(stream);
}

/**
 * @brief Sample a bounded signed integer per tile lane.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @param low Inclusive lower endpoint.
 * @param high Exclusive upper endpoint greater than low.
 * @return A signed integer represented as a two's complement u32 word.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value TileRandI(Value state, Value low, Value high) {
    /*
     * A 64-element tile maps one register to each of 64 logical lanes.
     * Derive a private stream so repeated calls keep the input unchanged.
     */
    Detail::Recording::Current().RequireGroup();
    const auto stream = RandInit(Detail::RandomState(state) + TileLane());
    return RandI(stream, low, high);
}

/**
 * @brief Sample a uniform float per tile lane.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @return An f32 sample in [0, 1).
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value TileRandF(Value state) {
    /*
     * A 64-element tile maps one register to each of 64 logical lanes.
     * Derive a private stream so repeated calls keep the input unchanged.
     */
    Detail::Recording::Current().RequireGroup();
    const auto stream = RandInit(Detail::RandomState(state) + TileLane());
    return RandF(stream);
}

/**
 * @brief Sample a bounded float per tile lane.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @param low Inclusive lower endpoint.
 * @param high Exclusive upper endpoint greater than low.
 * @return An f32 sample in the requested interval.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value TileRandF(Value state, Value low, Value high) {
    /*
     * A 64-element tile maps one register to each of 64 logical lanes.
     * Derive a private stream so repeated calls keep the input unchanged.
     */
    Detail::Recording::Current().RequireGroup();
    const auto stream = RandInit(Detail::RandomState(state) + TileLane());
    return RandF(stream, low, high);
}

namespace {

/**
 * @brief Approximate log(k!) using a shifted Stirling expansion.
 * @param k Nonnegative integer candidate represented as an f32 value.
 * @return Log factorial on the acceptance test's positive domain.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value LogFactorial(Value k) {
    /*
     * Use the first ten Bernoulli terms for arguments of at least seven.
     * Shift small arguments back using the gamma recurrence.
     */
    constexpr std::array kTerms{
        1.0f / 12,
        -1.0f / 360,
        1.0f / 1260,
        -1.0f / 1680,
        1.0f / 1188,
        -691.0f / 360360,
        1.0f / 156,
        -3617.0f / 122400,
        43867.0f / 244188,
        -174611.0f / 125400};
    const auto x       = k + 1.0f;
    const auto y       = Max(Constant(7), x);
    const auto inverse = 1.0f / y;
    const auto square  = inverse * inverse;
    auto       series  = Constant(kTerms.back());
    for (std::size_t i = kTerms.size() - 1; i; --i) {
        series = series * square + kTerms[i - 1];
    }
    auto result = series / y + 0.9189385332046727f + (y - 0.5f) * Detail::PositiveLog(y) - y;
    for (unsigned n = 6; n > 2; --n) {
        result = Select(x <= float(n), result - std::log(float(n)), result);
    }
    return Select(k < 2.0f, Constant(0), result);
}

/**
 * @brief Sample a positive Poisson mean below ten by multiplying uniforms.
 * @param state Mutable random stream.
 * @param rate Positive mean less than ten.
 * @return Unsigned event count.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value SmallPoisson(Value state, Value rate) {
    const auto threshold = Exp(Detail::NativeNegate(rate));
    const auto product   = Local(RandF(state));
    const auto count     = Local(UInt(0));
    While(
        [&] { return threshold < product.Get(); },
        [&] {
            count.Set(count.Get() + UInt(1));
            product.Set(product.Get() * RandF(state));
        });
    return count.Get();
}

/**
 * @brief Use Hoermann's transformed rejection sampler for means of at least ten.
 * @param state Mutable stream advanced by two draws for each proposed count.
 * @param rate Positive finite mean.
 * @return Unsigned event count.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value LargePoisson(Value state, Value rate) {
    /*
     * The envelope only depends on the mean. Most proposals pass the
     * squeeze test and avoid evaluating the log probability.
     */
    const auto b       = 0.931f + 2.53f * Sqrt(rate);
    const auto a       = -0.059f + 0.02483f * b;
    const auto squeeze = 0.9277f - 3.6224f / (b - 2.0f);
    const auto scale   = Detail::PositiveLog(1.1239f + 1.1328f / (b - 3.4f));
    const auto logRate = Detail::PositiveLog(rate);
    const auto zero = UInt(0), one = UInt(1);
    const auto pending = Local(one), count = Local(zero);
    While(
        [&] { return zero < pending.Get(); },
        [&] {
            const auto u     = RandF(state) - 0.5f;
            const auto v     = RandF(state);
            const auto width = 0.5f - Abs(u);

            /*
             * Reject the singular endpoint before division and keep negative
             * candidates in floating point until the sign check has succeeded.
             */
            If(0.0f < width, [&] {
                const auto k      = Floor((2.0f * a / width + b) * u + rate + 0.43f);
                const auto fast   = Select(0.07f <= width, Select(v <= squeeze, one, zero), zero);
                const auto narrow = Select(width < 0.013f, Select(width < v, one, zero), zero);
                If(zero < fast, [&] {
                    count.Set(ToUInt(k));
                    pending.Set(zero);
                });
                If((fast | narrow | Select(k < 0.0f, one, zero)) < one, [&] {
                    const auto logV = Select(
                        0.0f < v,
                        Detail::PositiveLog(Select(0.0f < v, v, Constant(1))),
                        AsFloat(UInt(0xff800000u)));
                    const auto ratio = logV + scale - Detail::PositiveLog(a / (width * width) + b);
                    If(ratio <= k * logRate - rate - LogFactorial(k), [&] {
                        count.Set(ToUInt(k));
                        pending.Set(zero);
                    });
                });
            });
        });
    return count.Get();
}

}  // namespace

/**
 * @brief Draw a Poisson event count from a mutable per-thread stream.
 * @param state Mutable local from RandInit.
 * @param rate Nonnegative finite f32 mean below 2^32.
 * @return An unsigned count, zero without a draw for a zero or unsupported mean.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value Poisson(Value state, Value rate) {
    const auto result = Local(UInt(0));
    If(0.0f < rate, [&] {
        If(rate < 10.0f, [&] { result.Set(SmallPoisson(state, rate)); });
        If(10.0f <= rate,
           [&] { If(rate < 4294967296.0f, [&] { result.Set(LargePoisson(state, rate)); }); });
    });
    return result.Get();
}

/**
 * @brief Draw a standard normal variate by Box-Muller transformation.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @return A scalar sample consuming two successive random words.
 * @throws std::logic_error For invalid types or recording scope.
 */
Value RandN(Value state) {
    /*
     * Order the two updates explicitly. C++ does not order function arguments.
     */
    const auto radius = Sqrt(-2.0f * Log(RandF(state) + 5.96e-8f));
    const auto angle  = RandF(state) * (2.0f * std::numbers::pi_v<float>);
    return radius * Cos(angle);
}

/**
 * @brief Sample the surface of a unit sphere.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @return A uniformly distributed direction.
 * @throws std::logic_error For invalid types or recording scope.
 */
Vector3 SampleUnitSphereSurface(Value state) {
    return PolarSample(state, false, false);
}

/**
 * @brief Sample the interior of a unit sphere.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @return A point uniform in volume.
 * @throws std::logic_error For invalid types or recording scope.
 */
Vector3 SampleUnitSphere(Value state) {
    return PolarSample(state, false, true);
}

/**
 * @brief Sample the unit cube centered at the origin.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @return Three independent centered coordinates.
 * @throws std::logic_error For invalid types or recording scope.
 */
Vector3 SampleUnitCube(Value state) {
    return {RandF(state) - 0.5f, RandF(state) - 0.5f, RandF(state) - 0.5f};
}

/**
 * @brief Draw a discrete index from a cumulative distribution.
 * @param state Local stream from RandInit, advanced once.
 * @param cdf Nondecreasing one-dimensional f32 input ending at one.
 * @return Sampled unsigned index.
 * @throws std::logic_error For invalid operand kinds or scope.
 */
Value SampleCdf(Value state, Value cdf) {
    return LowerBound(cdf, RandF(state));
}

/**
 * @brief Sample uniform triangle area.
 * @param state Mutable stream created by RandInit.
 * @return First two weights. The last is one minus their sum.
 * @throws std::logic_error For invalid types or recording scope.
 */
Vector2 SampleTriangle(Value state) {
    const auto radius = Sqrt(RandF(state));
    return {1.0f - radius, RandF(state) * radius};
}

/**
 * @brief Sample the unit circle.
 * @param state Mutable stream created by RandInit.
 * @return A unit planar direction.
 * @throws std::logic_error For invalid types or recording scope.
 */
Vector2 SampleUnitRing(Value state) {
    const auto angle = RandF(state) * (2.0f * std::numbers::pi_v<float>);
    return Circle(angle);
}

/**
 * @brief Sample uniform area inside the unit disk.
 * @param state Mutable stream created by RandInit.
 * @return A point on the closed disk.
 * @throws std::logic_error For invalid types or recording scope.
 */
Vector2 SampleUnitDisk(Value state) {
    const auto radius    = Sqrt(RandF(state));
    const auto direction = SampleUnitRing(state);
    return {radius * direction.x_, radius * direction.y_};
}

/**
 * @brief Sample the unit square centered at the origin.
 * @param state Mutable stream created by RandInit.
 * @return Independent coordinates in [-0.5, 0.5).
 * @throws std::logic_error For invalid types or recording scope.
 */
Vector2 SampleUnitSquare(Value state) {
    return {RandF(state) - 0.5f, RandF(state) - 0.5f};
}

/**
 * @brief Sample the upper hemisphere uniformly in solid angle.
 * @param state Mutable stream created by RandInit.
 * @return A unit direction with nonnegative z.
 * @throws std::logic_error For invalid types or recording scope.
 */
Vector3 SampleUnitHemisphereSurface(Value state) {
    return PolarSample(state, true, false);
}

/**
 * @brief Sample uniform volume inside the upper half ball.
 * @param state Mutable stream created by RandInit.
 * @return A point inside the unit ball with nonnegative z.
 * @throws std::logic_error For invalid types or recording scope.
 */
Vector3 SampleUnitHemisphere(Value state) {
    return PolarSample(state, true, true);
}

/**
 * @brief Capture a read-only stream without advancing it.
 * @param state Mutable RandInit local or an unsigned expression.
 * @return Current u32 seed word.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value Detail::RandomState(Value state) {
    return Recording::Current().Resolve(state).type_ == "local<u32>" ? state.Get() : state;
}

}  // namespace XOS::Parallix
