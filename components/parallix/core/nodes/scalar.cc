/**
 * @file scalar.cc
 * @brief Extend portable floating expressions with scalar functions and Warp rounding rules.
 */

#include "scalar.h"

#include "float64-access.h"

#include "float16-access.h"
#include "integer-access.h"
#include "index.h"

#include "../ir/recording.h"

#include <array>
#include <numbers>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Compute a truncated binary32 remainder without forming a floating quotient.
 * @param x Binary32 dividend.
 * @param y Binary32 divisor.
 * @return Remainder with the sign of x, or a quiet NaN for an invalid operation.
 * @throws std::logic_error For non-binary32 or inaccessible operands.
 */
Value Fmod(Value x, Value y) {
    /*
     * A subnormal uses the same exponent as the smallest normal.
     * The implicit bit is absent in that case.
     */
    const auto a = AsUInt(x), b = AsUInt(y);
    const auto left = a & UInt(0x7fffffffu), right = b & UInt(0x7fffffffu);
    const auto zero = UInt(0), one = UInt(1), hidden = UInt(0x800000);
    const auto significand = [&](Value word) {
        return (word & UInt(0x7fffff)) | Select(word < hidden, zero, hidden);
    };
    const auto exponent = [&](Value word) { return Max(word >> UInt(23), one); };
    const auto high = exponent(left), low = exponent(right);
    const auto delta   = Max(high, low) - low;
    const auto divisor = Max(significand(right), one);

    /*
     * Reduce before shifting so each group of eight bits fits in u32.
     * This also handles ratios larger than the largest finite float.
     */
    const auto remainder = Local(significand(left) % divisor);
    ForRange(
        delta >> UInt(3), [&](Value) { remainder.Set((remainder.Get() << UInt(8)) % divisor); });
    auto body = (remainder.Get() << (delta & UInt(7))) % divisor;

    /*
     * Normalize without crossing the subnormal boundary. Adding the
     * leading bit to exponent minus one encodes both cases exactly.
     */
    auto exponentLeft = low - one;
    for (unsigned shift = 16; shift; shift /= 2) {
        const auto move =
            Select(body < UInt(1u << (24 - shift)), Min(exponentLeft, UInt(shift)), zero);
        body         = body << move;
        exponentLeft = exponentLeft - move;
    }
    const auto magnitude = Select(body < one, zero, body + (exponentLeft << UInt(23)));
    const auto finite    = (a & UInt(0x80000000u)) | Select(left < right, left, magnitude);

    /*
     * Warp CPU prioritizes a signaling NaN over a quiet one. The left
     * operand wins equal classes. Quiet the chosen payload only after
     * deciding which sign and mantissa to retain.
     */
    const auto inf = UInt(0x7f800000), quiet = UInt(0x400000), invalid = UInt(0x7fc00000);
    const auto signaling = [&](Value body) { return body - UInt(0x7f800001) < UInt(0x3fffff); };
    const auto result    = Select(left < inf, Select(right < one, invalid, finite), invalid);
    const auto normal    = Select(inf < left, a | quiet, Select(inf < right, b | quiet, result));
    /*
     * Bitwise reduction has no arithmetic edge back to the dividend.
     * Warp passes its cotangent through unchanged and ignores the divisor.
     */
    const auto output =
        AsFloat(Select(signaling(left), a | quiet, Select(signaling(right), b | quiet, normal)));
    return Detail::Recording::Current().WithPullback(x, output, [](Value seed) { return seed; });
}

/**
 * @brief Discard the fractional part toward zero.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Trunc(Value value) {
    return Detail::Emit(Op::TRUNC, {value});
}

/**
 * @brief Round toward negative infinity.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Floor(Value value) {
    return Detail::Emit(Op::FLOOR, {value});
}

/**
 * @brief Round toward positive infinity.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Ceil(Value value) {
    return Detail::Emit(Op::CEIL, {value});
}

/**
 * @brief Compute the tangent in radians.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Tan(Value value) {
    return Detail::Emit(Op::TAN, {value});
}

/**
 * @brief Compute the inverse sine in radians for inputs in [-1, 1].
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Asin(Value value) {
    return Detail::Emit(Op::ASIN, {value});
}

/**
 * @brief Compute the inverse cosine in radians for inputs in [-1, 1].
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Acos(Value value) {
    return Detail::Emit(Op::ACOS, {value});
}

/**
 * @brief Compute the inverse tangent in radians.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Atan(Value value) {
    return Detail::Emit(Op::ATAN, {value});
}

/**
 * @brief Compute the hyperbolic sine.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Sinh(Value value) {
    return Detail::Emit(Op::SINH, {value});
}

/**
 * @brief Compute the hyperbolic cosine.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Cosh(Value value) {
    return Detail::Emit(Op::COSH, {value});
}

/**
 * @brief Compute the hyperbolic tangent.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Tanh(Value value) {
    return Detail::Emit(Op::TANH, {value});
}

/**
 * @brief Compute the polar angle in radians with the vertical coordinate first.
 * @param y Vertical coordinate.
 * @param x Horizontal coordinate.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Atan2(Value y, Value x) {
    return Detail::Emit(Op::ATAN2, {y, x});
}

/**
 * @brief Compute the polar angle in radians with the vertical coordinate first.
 * @param y Vertical coordinate.
 * @param x Horizontal coordinate.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Atan2(double y, Value x) {
    return Atan2(Detail::IsFloat64(x) ? Float64(y) : Constant(static_cast<float>(y)), x);
}

/**
 * @brief Compute the polar angle in radians with the vertical coordinate first.
 * @param y Vertical coordinate.
 * @param x Horizontal coordinate.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Atan2(Value y, double x) {
    return Atan2(y, Detail::IsFloat64(y) ? Float64(x) : Constant(static_cast<float>(x)));
}

/**
 * @brief Raise a positive base to a real power.
 * @param base Positive base for portable results.
 * @param exponent Real exponent.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Pow(Value base, Value exponent) {
    return Detail::Emit(Op::POW, {base, exponent});
}

/**
 * @brief Raise a positive base to a real power.
 * @param base Positive base for portable results.
 * @param exponent Real exponent.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Pow(double base, Value exponent) {
    return Pow(
        Detail::IsFloat64(exponent) ? Float64(base) : Constant(static_cast<float>(base)), exponent);
}

/**
 * @brief Raise a positive base to a real power.
 * @param base Positive base for portable results.
 * @param exponent Real exponent.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Pow(Value base, double exponent) {
    return Pow(
        base, Detail::IsFloat64(base) ? Float64(exponent) : Constant(static_cast<float>(exponent)));
}

/**
 * @brief Compute the natural exponential.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Exp(Value value) {
    return Detail::Emit(Op::EXP, {value});
}

/**
 * @brief Compute the natural logarithm of a positive value.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Log(Value value) {
    return Detail::Emit(Op::LOG, {value});
}

/**
 * @brief Compute the base-two logarithm of a positive value.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Log2(Value value) {
    return Detail::Emit(Op::LOG2, {value});
}

/**
 * @brief Compute the base-ten logarithm of a positive value.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Log10(Value value) {
    /*
     * Binary64 dispatch attaches its own rule using binary64 constants.
     */
    if (Detail::IsFloat64(value)) {
        return Detail::Emit(Op::LOG10, {value});
    }
    if (Detail::IsFloat16(value)) {
        /*
         * The forward function widens its input. Warp rounds the factors
         * in the derivative to the input precision before scaling the seed.
         */
        const auto result = Detail::NarrowLike(value, Log10(Float(value)));
        return Detail::Recording::Current().WithPullback(value, result, [value](Value seed) {
            const auto one = Detail::FloatLike(value, 1);
            return one / value * (one / Log(Detail::FloatLike(value, 10))) * seed;
        });
    }
    /*
     * The base conversion in the partial uses the rounded log of ten.
     * Moving the seed ahead of either reciprocal changes the result.
     */
    const auto output = Detail::Emit(Op::LOG10, {value});
    return Detail::Recording::Current().WithPullback(value, output, [value](Value seed) {
        return (1.0f / value) * (1.0f / 2.302585092994045684f) * seed;
    });
}

namespace {

/**
 * @brief Match promotion by the double conversion factor in Warp's binary32 angle functions.
 * @param value Angle in the source units.
 * @param factor Radians per degree or degrees per radian.
 * @return Converted angle with the derivative factor rounded before weighting.
 * @throws std::logic_error For an invalid scalar or recording scope.
 */
Value ConvertAngle(Value value, double factor) {
    /*
     * The final cast has its own conversion rule. Give the angular
     * derivative a fresh result so both rules remain independently usable.
     */
    const auto output = AsFloat(AsUInt(Float(Float64(value) * Float64(factor))));
    return Detail::Recording::Current().WithPullback(
        value, output, [factor](Value seed) { return static_cast<float>(factor) * seed; });
}

}  // namespace

/**
 * @brief Convert degrees to radians.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Radians(Value value) {
    if (Detail::IsFloat64(value)) {
        return value * Float64(0.01745329251994329577);
    }
    if (Detail::IsFloat16(value)) {
        /*
         * The forward function widens its input. Warp rounds the factors
         * in the derivative to the input precision before scaling the seed.
         */
        const auto result = Detail::NarrowLike(value, Radians(Float(value)));
        return Detail::Recording::Current().WithPullback(value, result, [value](Value seed) {
            return Detail::FloatLike(value, std::numbers::pi_v<float> / 180.0f) * seed;
        });
    }
    return ConvertAngle(value, 0.01745329251994329577);
}

/**
 * @brief Convert radians to degrees.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Degrees(Value value) {
    if (Detail::IsFloat64(value)) {
        return value * Float64(57.29577951308232087679);
    }
    if (Detail::IsFloat16(value)) {
        /*
         * The forward function widens its input. Warp rounds the factors
         * in the derivative to the input precision before scaling the seed.
         */
        const auto result = Detail::NarrowLike(value, Degrees(Float(value)));
        return Detail::Recording::Current().WithPullback(value, result, [value](Value seed) {
            return Detail::FloatLike(value, 180.0f / std::numbers::pi_v<float>) * seed;
        });
    }
    return ConvertAngle(value, 57.29577951308232087679);
}

/**
 * @brief Extract the signed fractional part using truncation.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Frac(Value value) {
    if (Detail::IsFloat64(value)) {
        const auto result      = value - Trunc(value);
        const auto [low, high] = Bits64(result);
        return Detail::Recording::Current().WithPullback(
            value, AsFloat64(low, high), [](Value) { return Float64(0); });
    }
    if (Detail::IsFloat16(value)) {
        /*
         * Warp declares frac non-differentiable even between integer points.
         */
        const auto result = Detail::NarrowLike(value, Frac(Float(value)));
        return Detail::Recording::Current().WithPullback(
            value, result, [](Value seed) { return Detail::FloatLike(seed, 0); });
    }
    return value - Trunc(value);
}

/**
 * @brief Return negative one for negative inputs and positive one otherwise.
 * @param value Source scalar.
 * @return A scalar with the original integer or floating type.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Sign(Value value) {
    if (Detail::IsFloat16(value) || Detail::IsFloat64(value)) {
        const auto zero = Detail::FloatLike(value, 0);
        return Select(value < zero, Detail::FloatLike(value, -1), Detail::FloatLike(value, 1));
    }
    if (Detail::IsInteger(value)) {
        const auto zero = Detail::IntegerLike(value, 0), one = Detail::IntegerLike(value, 1);
        return Select(value < zero, Detail::IntegerLike(value, UINT64_MAX), one);
    }
    return Select(value < 0.0f, Constant(-1.0f), Constant(1.0f));
}

/**
 * @brief Return one for negative inputs and zero otherwise.
 * @param value Source scalar.
 * @return A scalar with the original integer or floating type.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Step(Value value) {
    if (Detail::IsFloat16(value) || Detail::IsFloat64(value)) {
        const auto zero = Detail::FloatLike(value, 0);
        return Select(value < zero, Detail::FloatLike(value, 1), zero);
    }
    if (Detail::IsInteger(value)) {
        const auto zero = Detail::IntegerLike(value, 0), one = Detail::IntegerLike(value, 1);
        return Select(value < zero, one, zero);
    }
    return Select(value < 0.0f, Constant(1.0f), Constant(0.0f));
}

/**
 * @brief Return one for nonzero inputs and zero otherwise.
 * @param value Source scalar.
 * @return A scalar with the original integer or floating type.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Nonzero(Value value) {
    if (Detail::IsFloat64(value)) {
        return Select(Abs(value) <= Float64(0), Float64(0), Float64(1));
    }
    if (Detail::IsFloat16(value)) {
        const auto zero = Detail::FloatLike(value, 0);
        return Select((Bits16(value) & UInt(0x7fff)) < UInt(1), zero, Detail::FloatLike(value, 1));
    }
    if (Detail::IsInteger(value)) {
        const auto zero = Detail::IntegerLike(value, 0), one = Detail::IntegerLike(value, 1);
        return Select(Detail::IntegerTruth(value), one, zero);
    }
    return Select(Abs(value) <= 0.0f, Constant(0.0f), Constant(1.0f));
}

/**
 * @brief Round finite values to nearest with ties away from zero.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Round(Value value) {
    if (Detail::IsFloat64(value)) {
        return Detail::Round64(value, false);
    }
    if (Detail::IsFloat16(value)) {
        return Detail::NarrowLike(value, Round(Float(value)));
    }
    /*
     * Compare the fraction separately. Adding half before truncation can
     * round an input immediately below the midpoint up to the next integer.
     */
    const auto base = Trunc(value);
    return Select(Abs(value - base) < 0.5f, base, base + Sign(value));
}

/**
 * @brief Round finite values to nearest with ties to even.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Rint(Value value) {
    if (Detail::IsFloat64(value)) {
        return Detail::Round64(value, true);
    }
    if (Detail::IsFloat16(value)) {
        return Detail::NarrowLike(value, Rint(Float(value)));
    }
    /*
     * A half-integer is a tie. Test parity on the truncated magnitude so
     * negative inputs use exactly the same rule as positive ones.
     */
    const auto base     = Trunc(value);
    const auto fraction = Abs(value - base);
    const auto even     = Abs(Frac(base * 0.5f)) <= 0.0f;
    const auto away     = base + Sign(value);
    const auto tie      = Select(even, base, away);
    return Select(fraction < 0.5f, base, Select(0.5f < fraction, away, tie));
}

/**
 * @brief Evaluate clamped cubic Hermite interpolation.
 * @param low Lower floating edge.
 * @param high Matching upper edge distinct from low.
 * @param value Floating coordinate.
 * @return A value in the unit interval with the original precision.
 * @throws std::logic_error For invalid operand kinds or scope.
 */
Value SmoothStep(Value low, Value high, Value value) {
    /*
     * Each intermediate, including both differences, rounds separately.
     */
    const auto scalar = [&](float x) { return Detail::FloatLike(low, x); };
    const auto x      = Min(Max(scalar(0), (value - low) / (high - low)), scalar(1));
    const auto result = x * x * (scalar(3) - scalar(2) * x);

    /*
     * Differentiate the original edge and coordinate values. Expanding
     * the cubic's derivative changes intermediate rounding and endpoint
     * behavior when the interval is reversed.
     */
    auto output = result;
    if (Detail::IsFloat64(result)) {
        const auto [lo, hi] = Bits64(result);
        output              = AsFloat64(lo, hi);
    }
    return Detail::Recording::Current().WithPullbacks(
        std::array{low, high, value}, output, [=](Value seed) {
            const auto zero = Detail::FloatLike(seed, 0);
            const auto six  = Detail::FloatLike(seed, 6);
            const auto span = low - high, left = low - value, right = high - value;
            const auto cube = span * span * span, fourth = cube * span;
            const auto weighted = [&](Value partial) {
                return Select(
                    zero <= right / span, zero, Select(left / span <= zero, zero, seed * partial));
            };
            return std::vector<Value>{
                weighted(six * left * right * right / fourth),
                weighted((value - high) * (six * left * left) / fourth),
                weighted(six * left * right / cube)};
        });
}

/**
 * @brief Test the IEEE magnitude for any NaN payload.
 * @param x Floating scalar snapshot.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
Value IsNan(Value x) {
    if (Detail::IsFloat64(x)) {
        const auto [low, high] = Bits64(x);
        const auto magnitude = (high & UInt(0x7fffffffu)) | Select(UInt(0) < low, UInt(1), UInt(0));
        return UInt(0x7ff00000) < magnitude;
    }
    if (Detail::IsFloat16(x)) {
        x = Float(x);
    }
    return UInt(0x7f800000u) < (AsUInt(x) & UInt(0x7fffffffu));
}

/**
 * @brief Detect either signed infinity.
 * @param x Floating scalar snapshot.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
Value IsInf(Value x) {
    if (Detail::IsFloat64(x)) {
        const auto [low, high] = Bits64(x);
        const auto magnitude = (high & UInt(0x7fffffffu)) | Select(UInt(0) < low, UInt(1), UInt(0));
        return (magnitude ^ UInt(0x7ff00000)) < UInt(1);
    }
    if (Detail::IsFloat16(x)) {
        x = Float(x);
    }
    return ((AsUInt(x) & UInt(0x7fffffffu)) ^ UInt(0x7f800000u)) < UInt(1);
}

/**
 * @brief Reject both infinities and NaNs.
 * @param x Floating scalar snapshot.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
Value IsFinite(Value x) {
    if (Detail::IsFloat64(x)) {
        const auto [low, high] = Bits64(x);
        const auto magnitude = (high & UInt(0x7fffffffu)) | Select(UInt(0) < low, UInt(1), UInt(0));
        return magnitude < UInt(0x7ff00000);
    }
    if (Detail::IsFloat16(x)) {
        x = Float(x);
    }
    return (AsUInt(x) & UInt(0x7fffffffu)) < UInt(0x7f800000u);
}

/**
 * @brief Replace the sign bit without changing the magnitude.
 * @param x Floating scalar snapshot.
 * @param y Source of the sign bit.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
Value CopySign(Value x, Value y) {
    if (Detail::IsFloat64(x)) {
        return Detail::CopySign64(x, y);
    }
    if (Detail::IsFloat16(x)) {
        Detail::CheckFloat16(x, y);
        /*
         * Compare sign bits so negative zero follows the same path as a
         * negative nonzero input. The sign source has no derivative.
         */
        const auto result = Detail::NarrowLike(x, CopySign(Float(x), Float(y)));
        return Detail::Recording::Current().WithPullback(x, result, [=](Value seed) {
            return Select((Bits16(x) ^ Bits16(y)) < UInt(0x8000), seed, -seed);
        });
    }
    /*
     * Record the magnitude derivative before losing the floating operands
     * to integer bit operations. Test signs directly, including negative zero.
     */
    const auto output = AsFloat((AsUInt(x) & UInt(0x7fffffffu)) | (AsUInt(y) & UInt(0x80000000u)));
    return Detail::Recording::Current().WithPullback(x, output, [x, y](Value seed) {
        return Select(
            (AsUInt(x) ^ AsUInt(y)) < UInt(0x80000000u), seed, Detail::NativeNegate(seed));
    });
}

/**
 * @brief Compute the real cube root in the operand precision, preserving signed zero.
 * @param x Floating scalar snapshot.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
Value Cbrt(Value x) {
    return Detail::Emit(Op::CBRT, {x});
}

/**
 * @brief Compute the error function.
 * @param x Source scalar.
 * @return Scalar graph result.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Erf(Value x) {
    return Detail::Emit(Op::ERF, {x});
}

/**
 * @brief Compute the complementary error function.
 * @param x Source scalar.
 * @return Scalar graph result.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Erfc(Value x) {
    return Detail::Emit(Op::ERFC, {x});
}

/**
 * @brief Compute the inverse error function.
 * @param x Source scalar.
 * @return Scalar graph result.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value ErfInv(Value x) {
    return Detail::Emit(Op::ERFINV, {x});
}

/**
 * @brief Compute the inverse complementary error function.
 * @param x Source scalar.
 * @return Scalar graph result.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value ErfcInv(Value x) {
    return Detail::Emit(Op::ERFCINV, {x});
}

}  // namespace XOS::Parallix
