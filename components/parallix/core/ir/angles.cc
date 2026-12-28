/**
 * @file angles.cc
 * @brief Reduce circular functions in the graph using binary32 and unsigned words.
 */

#include "angles.h"

#include "guarded.h"
#include "kernel.h"
#include "../nodes/index.h"
#include "../nodes/scalar.h"

#include <numbers>

namespace XOS::Parallix::Detail {
namespace {

using namespace Guarded;

/**
 * @brief Reduce a positive large angle by multiplying its significand by 2/pi.
 * @param magnitude Positive finite binary32 encoding above 8192.
 * @return Quadrant modulo four followed by the two reduced radian words.
 * @throws std::logic_error For an invalid operand or scope.
 */
std::array<Value, 3> LargeAngle(Value magnitude) {
    /*
     * The 256 leading fractional bits of 2/pi, least significant digit
     * first. Multiplication by a 24-bit integer retains at least 128
     * fractional bits even at the largest finite binary32 exponent.
     */
    constexpr std::array kDigits{
        0xc561u,
        0xdebbu,
        0x63abu,
        0xfe51u,
        0x9041u,
        0x3c43u,
        0x9599u,
        0xdb62u,
        0xddc0u,
        0xf534u,
        0x57d1u,
        0xfc27u,
        0x1529u,
        0x4e44u,
        0x836eu,
        0xa2f9u};
    const auto            mask = UInt(65535), shift = UInt(16);
    const auto            m  = (magnitude & UInt(0x7fffffu)) | UInt(0x800000u);
    const auto            lo = m & mask, hi = m >> shift;
    std::array<Value, 10> words{};
    auto                  carry = UInt(0);
    for (std::size_t i = 0; i < kDigits.size(); ++i) {
        /*
         * A 16-bit partial product plus a 16-bit carry fits a word.
         * Fold the upper carry into the high product independently.
         */
        const auto digit  = UInt(kDigits[i]);
        const auto bottom = lo * digit + (carry & mask);
        carry             = hi * digit + (bottom >> shift) + (carry >> shift);
        if (i % 2 == 0) {
            words[i / 2] = bottom & mask;
        } else {
            words[i / 2] = words[i / 2] | (bottom << shift);
        }
    }
    words[8] = carry;
    words[9] = UInt(0);

    /*
     * The integer boundary is at bit 256 + 23 - e. Select a five-word
     * window starting 96 bits below it without dynamic memory accesses.
     */
    const auto           offset = UInt(310) - (magnitude >> UInt(23));
    const auto           start = offset >> UInt(5), skip = offset & UInt(31);
    std::array<Value, 5> window{};
    for (std::size_t i = 0; i < window.size(); ++i) {
        auto value = words[i + 1];
        for (unsigned j = 2; j <= 5; ++j) {
            value = Select(start < UInt(j), value, words[i + j]);
        }
        window[i] = value;
    }
    const auto read = [&](unsigned index) {
        const auto left = window[index + 1] << (UInt(32) - skip);
        return (window[index] >> skip) | Select(skip < UInt(1), UInt(0), left);
    };
    /*
     * Complement the fractional words when rounding up. Form the small
     * distance to the nearest integer directly to avoid cancellation.
     */
    const auto top = read(2);
    const auto up = top >> UInt(31), flip = UInt(0) - up;
    const auto quadrant = (read(3) + up) & UInt(3);
    const auto a = top ^ flip, b = read(1) ^ flip, c = read(0) ^ flip;
    auto       fraction = Normalize(Float(b & mask) * 0x1p-64f, Float(c) * 0x1p-96f);
    for (const auto& term :
         {Float(b >> shift) * 0x1p-48f, Float(a & mask) * 0x1p-32f, Float(a >> shift) * 0x1p-16f}) {
        fraction = Sum({term, Constant(0)}, fraction);
    }
    const auto angle       = Product(fraction, Split(std::numbers::pi / 2));
    const auto signedAngle = Choose(UInt(0) < up, Negate(angle), angle);
    return {quadrant, signedAngle.high_, signedAngle.low_};
}

/**
 * @brief Recover the phase error from rounding the scaled angle to binary64.
 * @param input Nonnegative finite binary32 radians through 8192.
 * @return Signed radian correction for the short paired reduction.
 * @throws std::logic_error Outside an active recording.
 */
Value PhaseCorrection(Value input) {
    /*
     * The joint host operation rounds x * (2/pi) before subtracting the
     * integer quadrant. Only the discarded 23 or 24 bits and the parity
     * bit of the product are needed. The multiplier significand is
     * 0x145f306dc9c883. At mantissa 0xc90fdb the product gains one bit.
     */
    const auto bits    = AsUInt(input);
    const auto m       = (bits & UInt(0x7fffffu)) | UInt(0x800000u);
    const auto product = m * UInt(0x1c9c883u);
    const auto unit    = Select(m < UInt(0xc90fdbu), UInt(1u << 23), UInt(1u << 24));
    const auto low     = product & (unit - UInt(1));
    const auto parity  = (product & unit) >> Select(m < UInt(0xc90fdbu), UInt(23), UInt(24));
    const auto up      = (unit >> UInt(1)) < low + parity;
    const auto error   = Select(up, Float(unit - low), -Float(low));
    /*
     * Apply the reciprocal constant's own relative error separately.
     * Very small angles bypass the correction and need no subnormal
     * powers of two. Larger inputs use the full reduction.
     */
    const auto power      = Max(bits >> UInt(23), UInt(77)) - UInt(76);
    const auto scale      = AsFloat(power << UInt(23)) * (std::numbers::pi_v<float> / 2);
    const auto correction = error * scale + input * 6.182238607512212e-17f;
    return Select(input < 0.5f, Constant(0), Select(input < 128.0f, correction, Constant(0)));
}

/**
 * @brief Reduce the magnitude of a finite angle to the nearest multiple of pi/2.
 * @param magnitude Absolute binary32 encoding.
 * @param paired Match the short reduction used by the joint rotation call.
 * @return Quadrant and the high and low words of the reduced angle.
 * @throws std::logic_error For invalid operands.
 */
std::array<Value, 3> Reduce(Value magnitude, bool paired) {
    /*
     * In the common range the first two products are exact. Split off
     * the remaining constant before subtracting it from the residual.
     */
    const auto large  = UInt(0x46000000u) < magnitude;
    const auto input  = AsFloat(Select(large, UInt(0), magnitude));
    const auto q      = Floor(input * (2.0f / std::numbers::pi_v<float>)+0.5f);
    const auto first  = input - q * 1.5703125f;
    const auto second = q * -0.0004837512969970703125f;
    const auto tail   = Product({q, Constant(0)}, Split(-7.549789954891882169e-8));
    auto       angle  = Sum(Sum({first, Constant(0)}, {second, Constant(0)}), tail);
    if (paired) {
        angle = Sum(angle, {PhaseCorrection(input), Constant(0)});
    }
    const auto quadrant = Local(ToUInt(q) & UInt(3));
    const auto high = Local(angle.high_), low = Local(angle.low_);
    If(large, [&] {
        const auto full = LargeAngle(magnitude);
        quadrant.Set(full[0]);
        high.Set(full[1]);
        low.Set(full[2]);
    });
    return {quadrant.Get(), high.Get(), low.Get()};
}

/**
 * @brief Evaluate the principal angle for nonnegative coordinates.
 * @param y Absolute ordinate including its residual.
 * @param x Absolute abscissa including its residual.
 * @param negativeX True for negative abscissas, including minus zero.
 * @return Nonnegative principal angle.
 * @throws std::logic_error For invalid operands.
 */
Value Principal(Pair y, Pair x, Value negativeX) {
    /*
     * Reflect into one octant. Handle two infinities as equal magnitudes,
     * and map the all-zero ratio to zero before any division.
     */
    const auto swap = x.high_ < y.high_;
    const auto a = Choose(swap, x, y), b = Choose(swap, y, x);
    const auto finite = b.high_ < AsFloat(UInt(0x7f800000u));
    const auto safe   = Choose(0.0f < b.high_, Choose(finite, b, Split(1)), Split(1));
    const auto ratio =
        Choose(finite, Quotient(a, safe), Choose(IsInf(a.high_), Split(1), Split(0)));
    /*
     * Rotate the upper half of this octant by pi/4. On the reduced
     * interval the omitted alternating term is at most 2e-13.
     */
    const auto rotate = (std::numbers::sqrt2_v<float> - 1.0f) < ratio.high_;
    const auto t    = Choose(rotate, Quotient(Sum(ratio, Split(-1)), Sum(ratio, Split(1))), ratio);
    const auto z    = Negate(Product(t, t));
    auto       tail = Constant(1.0f / 29.0f);
    for (int n = 27; n >= 11; n -= 2) {
        tail = 1.0f / n + z.high_ * tail;
    }
    Pair polynomial{tail, Constant(0)};
    for (int n = 9; n >= 1; n -= 2) {
        polynomial = Sum(Split(1.0 / n), Product(z, polynomial));
    }
    /*
     * Apply the quadrant corrections before rounding. The angle range
     * ends at the largest binary32 number not greater than mathematical pi.
     */
    const auto angle    = Product(t, polynomial);
    const auto sector   = Choose(rotate, Sum(Split(std::numbers::pi / 4), angle), angle);
    const auto positive = Choose(swap, Sum(Split(std::numbers::pi / 2), Negate(sector)), sector);
    const auto full = Choose(negativeX, Sum(Split(std::numbers::pi), Negate(positive)), positive);
    return Min(full.high_, 0x1.921fb4p1f);
}

/**
 * @brief Coefficients of t + t^3 P(t^2) on the first octant, highest degree first.
 * @details Generated by benchmark/parallix/angle-coefficients.py. The binary
 * function uses the direct approximation even after exchanging coordinates.
 */
constexpr std::array kDirect{
    0.0029352921848041758,
    -0.016440291381744746,
    0.04335532485673433,
    -0.075668375703327004,
    0.10674166044600002,
    -0.14213502049541907,
    0.19994132374677706,
    -0.33333173804979299};

/**
 * @brief Coefficients weighted by the spacing of pi/2 - atan(t) for unary inputs above one.
 */
constexpr std::array kComplementary{
    0.0024539688403895574,
    -0.01442376221045409,
    0.039901217423606208,
    -0.072564695021731504,
    0.10518397898364172,
    -0.14170716783973838,
    0.19988352196055142,
    -0.3333288936001001};

/**
 * @brief Evaluate an inverse tangent on the unit interval and undo the exchange of axes.
 * @param ratio Reduced nonnegative argument with its division residual.
 * @param swap Whether the ordinate exceeded the abscissa in magnitude.
 * @param unary Use the complementary fit for exchanged unary inputs.
 * @return Leading angle and residual in the first quadrant.
 * @throws std::logic_error For incompatible recordings.
 */
Pair FirstQuadrant(Pair ratio, Value swap, bool unary) {
    /*
     * Keep the residual until after the last quadrant adjustment.
     * Choosing the coefficients before evaluation shares one Horner chain.
     */
    const auto square      = Product(ratio, ratio);
    const auto coefficient = [&](std::size_t index) {
        const auto direct = Split(kDirect[index]);
        return unary ? Choose(swap, Split(kComplementary[index]), direct) : direct;
    };
    auto polynomial = coefficient(0);
    for (std::size_t i = 1; i < kDirect.size(); ++i) {
        polynomial = Sum(Product(polynomial, square), coefficient(i));
    }
    const auto angle = Sum(ratio, Product(Product(square, ratio), polynomial));
    return Choose(swap, Sum(Split(std::numbers::pi / 2), Negate(angle)), angle);
}

/**
 * @brief Resolve an atan2 midpoint using the two rounded factors of the reference approximation.
 * @param units Exact positive midpoint in units of the least positive binary32 number.
 * @param lower Integer part of the midpoint.
 * @return One for the upper neighbor or zero for the lower neighbor.
 * @throws std::logic_error For incompatible recordings.
 * @details See benchmark/parallix/polar-midpoints.py for the derivation and full range test.
 */
Value PolarMidpoint(Value units, Value lower) {
    /*
     * Normalize the odd numerator to a 24-bit integer m. Only the low
     * 25 product bits affect rounding m*a to binary64. The carry at the
     * binade boundary doubles the spacing. Resolve product ties to even.
     */
    const auto m         = (AsUInt(units) & UInt(0x7fffffu)) | UInt(0x800000u);
    const auto step      = Select(m < UInt(14598438), UInt(1u << 23), UInt(1u << 24));
    const auto product   = m * UInt(0x010ff374u);
    const auto remainder = product & (step - UInt(1));
    const auto odd       = Select(UInt(0) < (product & step), UInt(1), UInt(0));
    const auto carry     = Select((step >> UInt(1)) < remainder + odd, step, UInt(0));
    const auto error     = Float(carry) - Float(remainder);

    /*
     * Let d = (1 - a*b) * 2^52. The second rounded product retains
     * the midpoint when error >= (d*m - 2^22)/b. Split off m/2 and
     * the nearest integer so the remaining comparison fits binary32.
     * A retained midpoint rounds up only for odd lower neighbors.
     */
    const auto value = Float(m);
    const auto high  = (error - value * 0.5f) + 4820293.0f;
    const auto low   = 0.07715142845144204f - 0.009656874294617201f * value;
    return Select(high < low, UInt(0), lower & UInt(1));
}

/**
 * @brief Restore a very small ratio without performing arithmetic on subnormals.
 * @param quotient Significand quotient in [0.5,2).
 * @param gap Difference between normalized exponents, at least 28 when used.
 * @return Binary32 magnitude bits, with subnormal results rounded in units of 2^-149.
 * @throws std::logic_error For incompatible recordings.
 */
Value TinyRatio(Pair quotient, Value gap) {
    /*
     * Above the subnormal range the shift is exact. Otherwise scale both
     * words into mantissa units and round once. The reference computes
     * a rounded polynomial even at exact midpoints. Outside a tie the
     * division residual decides. A gap beyond 150 rounds to zero.
     */
    const auto normal   = AsUInt(quotient.high_) - (gap << UInt(23));
    const auto exponent = Min(UInt(151), Max(UInt(126), gap));
    const auto scale    = AsFloat((UInt(276) - exponent) << UInt(23));
    const auto units    = quotient.high_ * scale;
    const auto whole = Floor(units), fraction = units - whole;
    const auto lower = ToUInt(whole);
    const auto tie   = PolarMidpoint(units, lower);
    const auto above =
        Select(quotient.low_ < 0.0f, UInt(0), Select(0.0f < quotient.low_, UInt(1), tie));
    const auto increment =
        Select(fraction < 0.5f, UInt(0), Select(0.5f < fraction, UInt(1), above));
    return Select(gap < UInt(126), normal, lower + increment);
}

}  // namespace

/**
 * @brief Evaluate sine, cosine and tangent from a common quadrant reduction.
 * @param x Angle in radians, including subnormals and signed zeros.
 * @param paired Use the joint rotation approximation when no tangent is requested.
 * @return Sine and cosine, then tangent for ordinary scalar calls or zero for a pair.
 * @throws std::logic_error For an invalid recording or operand type.
 */
std::array<Value, 3> Periodic(Value x, bool paired) {
    const auto raw = AsUInt(x), mag = raw & UInt(0x7fffffffu);
    const auto reduced = Reduce(mag, paired);
    const Pair r{reduced[1], reduced[2]};
    const auto z = Product(r, r);
    Pair       sine, cosine;
    if (paired) {
        /*
         * The joint rotation call uses an even degree-eight cosine and
         * an odd degree-nine sine on [-pi/4, pi/4]. Generate both
         * with benchmark/parallix/rotation-coefficients.py. The lowest
         * cosine terms account for paired Darwin rounding intervals.
         * Keep both words through the last multiply before rounding.
         */
        constexpr std::array kSinc{
            2.7173532441327439e-06,
            -0.00019839203144939648,
            0.0083333287860549166,
            -0.16666666631635529,
            0.99999999999568168};
        constexpr std::array kCos{
            2.4379929375956878e-05,
            -0.0013886619210252882,
            0.041666616739207629,
            -0.49999999615428586,
            0.99999999995247912};
        sine   = Series(z, kSinc);
        cosine = Series(z, kCos);
    } else {
        /*
         * Evaluate the two Taylor tails in binary32. Retain the corrections
         * in the dominant low powers and when dividing to obtain tangent.
         */
        auto s = Constant(-1.0f / 1307674368000.0f);
        for (float c : {1.0f / 6227020800, -1.0f / 39916800, 1.0f / 362880, -1.0f / 5040}) {
            s = c + z.high_ * s;
        }
        auto c = Constant(-1.0f / 87178291200.0f);
        for (float coefficient : {1.0f / 479001600, -1.0f / 3628800, 1.0f / 40320, -1.0f / 720}) {
            c = coefficient + z.high_ * c;
        }
        sine   = {s, Constant(0)};
        cosine = {c, Constant(0)};
        for (const double factor : {1.0 / 120, -1.0 / 6, 1.0}) {
            sine = Sum(Split(factor), Product(z, sine));
        }
        for (const double factor : {1.0 / 24, -0.5, 1.0}) {
            cosine = Sum(Split(factor), Product(z, cosine));
        }
    }
    sine = Product(r, sine);
    /*
     * The high quadrant bit changes both signs and cancels in tangent.
     * Do not divide already rounded sine and cosine values.
     */
    const auto q           = reduced[0];
    const auto odd         = UInt(0) < (q & UInt(1));
    const auto numerator   = Choose(odd, cosine, sine);
    const auto denominator = Choose(odd, Negate(sine), cosine);
    const auto tangent     = paired ? Pair{} : Quotient(numerator, denominator);
    const auto flip        = (q >> UInt(1)) << UInt(31);
    const auto sign        = raw & UInt(0x80000000u);
    /*
     * Avoid floating-point operations on the tiny original input.
     * Preserve the sign and payload of NaNs, and quiet infinities.
     */
    const auto tiny    = mag < UInt(0x39000000u);
    const auto finite  = mag < UInt(0x7f800000u);
    const auto invalid = Select(UInt(0x7f800000u) < mag, raw | UInt(0x400000u), UInt(0x7fc00000u));
    const auto result  = [&](Value small, Value normal) {
        return AsFloat(Select(finite, Select(tiny, small, normal), invalid));
    };
    return {
        result(raw, AsUInt(numerator.high_) ^ flip ^ sign),
        result(UInt(0x3f800000u), AsUInt(denominator.high_) ^ flip),
        paired ? Constant(0) : result(raw, AsUInt(tangent.high_) ^ sign)};
}

/**
 * @brief Evaluate the inverse tangent of one argument or a coordinate pair.
 * @param y Ordinate.
 * @param x Abscissa, one in the unary case.
 * @param unary Apply the unary inverse tangent range limit.
 * @return Signed angle, including both sides of the branch cut.
 * @throws std::logic_error For an invalid recording or operand type.
 */
Value PolarAngle(Value y, Value x, bool unary) {
    /*
     * Unary arguments below 2^-13 round to the input. At the far end
     * the unary result saturates just below pi/2, even at infinity.
     */
    const auto rawY = AsUInt(y), b = rawY & UInt(0x7fffffffu);
    const auto sign = rawY & UInt(0x80000000u);
    const auto inf = UInt(0x7f800000u), quiet = UInt(0x400000u);
    if (unary) {
        const auto magnitude   = AsFloat(Min(b, UInt(0x4d800000u)));
        const auto swap        = UInt(0x3f800000u) < b;
        const auto denominator = Select(swap, magnitude, Constant(1));
        const auto ratio =
            Choose(swap, Quotient(Split(1), {denominator, Constant(0)}), {magnitude, Constant(0)});
        const auto angle   = FirstQuadrant(ratio, swap, true);
        const auto rounded = Min(AsUInt(angle.high_), UInt(0x3fc90fdau));
        const auto finite  = Select(b < UInt(0x39000000u), b, rounded);
        return AsFloat(Select(inf < b, rawY | quiet, sign | finite));
    }

    /*
     * Divide significands in a fixed range so neither the division
     * residual nor the inputs can be flushed to zero. Equal infinities
     * reduce to one. A zero numerator and a lone infinity reduce to zero.
     */
    const auto rawX = AsUInt(x), a = rawX & UInt(0x7fffffffu);
    const auto swap = a < b, negative = UInt(0x7fffffffu) < rawX;
    const auto small = Min(a, b), large = Max(a, b);
    const auto numerator = MagnitudeParts(small), denominator = MagnitudeParts(large);
    const auto quotient = Quotient({numerator[0], Constant(0)}, {denominator[0], Constant(0)});
    const auto gap      = denominator[1] - numerator[1];
    const auto scale    = AsFloat((UInt(127) - Min(gap, UInt(28))) << UInt(23));
    const auto regular  = UInt(0) < Select(large < inf, small, UInt(0));
    const auto ratio    = Choose(
        regular,
        {quotient.high_ * scale, quotient.low_ * scale},
        Choose(small < inf, Split(0), Split(1)));

    /*
     * A ratio below 2^-27 cannot alter the rounded quadrant constants.
     * Only the positive horizontal half-axis needs the unscaled quotient.
     */
    const auto first      = FirstQuadrant(ratio, swap, false);
    const auto full       = Choose(negative, Sum(Split(std::numbers::pi), Negate(first)), first);
    const auto angle      = Min(AsUInt(full.high_), UInt(0x40490fdau));
    const auto tiny       = UInt(27) < Select(regular, gap, UInt(0));
    const auto smallAngle = Select(tiny, TinyRatio(quotient, gap), angle);
    const auto result     = sign | Select(negative, angle, Select(swap, angle, smallAngle));

    /*
     * A signaling NaN takes precedence over a quiet NaN. Within either
     * class the ordinate supplies the sign and payload.
     */
    const auto propagated = Select(inf < b, rawY | quiet, Select(inf < a, rawX | quiet, result));
    const auto signalX =
        Select(a < UInt(0x7fc00000u), Select(inf < a, rawX | quiet, propagated), propagated);
    return AsFloat(Select(b < UInt(0x7fc00000u), Select(inf < b, rawY | quiet, signalX), signalX));
}

/**
 * @brief Evaluate an inverse sine or cosine from a clamped argument.
 * @param x Binary32 input in [-1,1].
 * @param cosine Select acos rather than asin.
 * @return Principal angle in radians.
 * @throws std::logic_error For an invalid recording or operand type.
 */
Value Arc(Value x, bool cosine) {
    /*
     * Carry the residual through sqrt(1-x*x). At an endpoint skip the
     * correction to the exact zero root. The original sign selects the
     * acos quadrant and the sign of asin, including negative zero.
     */
    const auto a = Abs(x);
    const Pair unit{a, Constant(0)};
    const auto square      = Sum(Split(1), Negate(Product(unit, unit)));
    const auto root        = Sqrt(square.high_);
    const auto denominator = Select(0.0f < root, 2.0f * root, Constant(1));
    const auto correction =
        (Fma(NativeNegate(root), root, square.high_) + square.low_) / denominator;
    const auto other = Normalize(root, correction);
    if (cosine) {
        return Principal(other, unit, UInt(0x7fffffffu) < AsUInt(x));
    }
    const auto result = Principal(unit, other, UInt(0) < UInt(0));
    return Select(AsUInt(a) < UInt(0x39000000u), x, CopySign(Min(result, 0x1.921fb4p0f), x));
}

}  // namespace XOS::Parallix::Detail
