/**
 * @file guarded.h
 * @brief Keep a leading binary32 word and its correction during math lowering.
 */

#ifndef PARALLIX_CORE_IR_GUARDED_H
#define PARALLIX_CORE_IR_GUARDED_H

#include "../nodes/index.h"
#include "../nodes/math.h"
#include "node.h"
#include "../nodes/scalar.h"

#include <array>

namespace XOS::Parallix::Detail::Guarded {

/**
 * @brief A normalized leading word and an absolute residual for a reduced argument.
 */
struct Pair {
    /**
     * @brief Leading binary32 word and its signed rounding correction.
     */
    Value high_, low_;
};

/**
 * @brief Split a host coefficient before emitting its two binary32 words.
 * @param value Finite coefficient of a reduced polynomial.
 * @return Leading coefficient and remaining low bits.
 * @throws std::logic_error Outside a graph recording.
 */
[[nodiscard]] inline Pair Split(double value) {
    const auto high = static_cast<float>(value);
    return {Constant(high), Constant(static_cast<float>(value - high))};
}

/**
 * @brief Fold a small correction into the leading word without discarding its residual.
 * @param a Leading term at least as large in magnitude as the correction.
 * @param b Low-order term.
 * @return Normalized sum.
 * @throws std::logic_error For an invalid recording.
 */
[[nodiscard]] inline Pair Normalize(Value a, Value b) {
    const auto sum = a + b;
    return {sum, b - (sum - a)};
}

/**
 * @brief Multiply two reduced arguments using the product residual.
 * @param a First reduced factor.
 * @param b Second reduced factor.
 * @return Renormalized product with one low-order correction.
 * @throws std::logic_error For incompatible recordings.
 */
[[nodiscard]] inline Pair Product(Pair a, Pair b) {
    const auto p     = a.high_ * b.high_;
    const auto error = Fma(a.high_, b.high_, NativeNegate(p));
    return Normalize(p, error + (a.high_ * b.low_ + a.low_ * b.high_));
}

/**
 * @brief Compute a sum where either leading word may dominate.
 * @param a First term.
 * @param b Second term.
 * @return Normalized sum after recovering cancellation in the high words.
 * @throws std::logic_error For incompatible recordings.
 */
[[nodiscard]] inline Pair Sum(Pair a, Pair b) {
    const auto s = a.high_ + b.high_, t = s - a.high_;
    const auto error = (a.high_ - (s - t)) + (b.high_ - t);
    return Normalize(s, error + (a.low_ + b.low_));
}

/**
 * @brief Divide two reduced numbers and correct the quotient with its residual.
 * @param a Numerator with low part.
 * @param b Nonzero denominator, scaled to keep the quotient finite.
 * @return Leading quotient and its remaining correction.
 * @throws std::logic_error For incompatible recordings.
 */
[[nodiscard]] inline Pair Quotient(Pair a, Pair b) {
    const auto q        = a.high_ / b.high_;
    const auto residual = Fma(NativeNegate(q), b.high_, a.high_) + (a.low_ - q * b.low_);
    return Normalize(q, residual / b.high_);
}

/**
 * @brief Negate both parts without changing their relative signs.
 * @param a Reduced value.
 * @return Negated expansion.
 * @throws std::logic_error For invalid operands.
 */
[[nodiscard]] inline Pair Negate(Pair a) {
    return {NativeNegate(a.high_), NativeNegate(a.low_)};
}

/**
 * @brief Select both parts with the same predicate.
 * @param condition Boolean expression.
 * @param yes Expansion used when true.
 * @param no Expansion used otherwise.
 * @return Selected expansion.
 * @throws std::logic_error For incompatible recordings.
 */
[[nodiscard]] inline Pair Choose(Value condition, Pair yes, Pair no) {
    return {Select(condition, yes.high_, no.high_), Select(condition, yes.low_, no.low_)};
}

/**
 * @brief Evaluate a guarded polynomial and correct each Horner step.
 * @param z Reduced argument in [-1,1].
 * @param coefficients Highest degree first.
 * @return Leading word and accumulated correction.
 * @throws std::logic_error For invalid operands.
 */
template <std::size_t N>
[[nodiscard]] inline Pair Series(Pair z, const std::array<double, N>& coefficients) {
    /*
     * The high-degree terms are small. Recover both product and sum
     * errors before folding their contribution into the next coefficient.
     */
    auto result = Split(coefficients.front());
    for (std::size_t i = 1; i < N; ++i) {
        result = Sum(Product(result, z), Split(coefficients[i]));
    }
    return result;
}

/**
 * @brief Normalize an unsigned binary32 magnitude for a scaled product or quotient.
 * @param raw Nonnegative binary32 encoding, with zero and infinity handled by the caller.
 * @return Significand in [1,2) and exponent biased by 276, in that order.
 * @throws std::logic_error For an invalid recording.
 */
[[nodiscard]] inline std::array<Value, 2> MagnitudeParts(Value raw) {
    /*
     * Integer conversion is exact for a subnormal significand. It also
     * avoids relying on the device retaining denormal floating-point inputs.
     */
    const auto tiny     = raw < UInt(0x800000u);
    const auto bits     = Select(tiny, AsUInt(Float(raw)), raw);
    const auto mantissa = AsFloat((bits & UInt(0x7fffffu)) | UInt(0x3f800000u));
    const auto exponent = (bits >> UInt(23)) + Select(tiny, UInt(0), UInt(149));
    return {mantissa, exponent};
}

/**
 * @brief Restore gradual underflow on an explicitly marked polar derivative step.
 * @param op Original binary opcode.
 * @param a Left operand after remapping.
 * @param b Right operand after remapping.
 * @param native Original arithmetic result after remapping.
 * @param initial True for final accumulation into a positive zero.
 * @return Corrected expression in the original type.
 * @throws std::logic_error For an unsupported step or incompatible operands.
 */
[[nodiscard]] Value RestorePolarStep(Op op, Value a, Value b, Value native, bool initial);

/**
 * @brief Round an expansion expressed in units of one integer.
 * @param value Nonnegative normalized expansion below 2^31.
 * @return Nearest integer, resolving exact ties to even.
 * @throws std::logic_error For incompatible recordings.
 */
[[nodiscard]] inline Value RoundUnits(Pair value) {
    const auto whole    = Floor(value.high_);
    const auto fraction = value.high_ - whole;
    const auto integer  = ToUInt(whole);
    const auto tie =
        Select(value.low_ < 0.0f, UInt(0), Select(0.0f < value.low_, UInt(1), integer & UInt(1)));
    const auto increment = Select(fraction < 0.5f, UInt(0), Select(0.5f < fraction, UInt(1), tie));
    return integer + increment;
}

/**
 * @brief Evaluate a weighted exponential with residual prior to scaling.
 * @param x Exponent with optional low correction.
 * @param weight Positive multiplier in [1/32,1].
 * @return Scaled expansion. Subnormal outputs are rounded to one word.
 * @throws std::logic_error For incompatible recordings.
 */
[[nodiscard]] Pair WeightedExp(Pair x, Pair weight);

}  // namespace XOS::Parallix::Detail::Guarded

#endif
