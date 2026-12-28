/**
 * @file gradual.cc
 * @brief Preserve individual binary32 roundings in inverse tangent derivatives.
 */

#include "guarded.h"

#include "../nodes/index.h"
#include "../nodes/scalar.h"

#include <stdexcept>

namespace XOS::Parallix::Detail::Guarded {
namespace {

/**
 * @brief Add positive squares even if one or both are subnormal.
 * @param a First nonnegative squared component.
 * @param b Second nonnegative squared component.
 * @param native Original sum, including the exceptional operand policy.
 * @return Sum with gradual underflow.
 * @throws std::logic_error For incompatible recordings.
 */
Value Radius(Value a, Value b, Value native) {
    /*
     * An input below the normal threshold can affect rounding up to
     * exponent -102. In that range move the sum up by 64 exponents.
     * The subnormal region is an exact integer lattice at that scale.
     */
    const auto x = AsUInt(a), y = AsUInt(b);
    const auto bias = UInt(64u << 23);
    const auto lift = [&](Value word) {
        return Select(word < UInt(0x800000u), Float(word) * 0x1p-85f, AsFloat(word + bias));
    };
    const auto scaled   = lift(x) + lift(y);
    const auto tiny     = AsUInt(scaled) < UInt(65u << 23);
    const auto units    = ToUInt(Select(tiny, scaled, Constant(0)) * 0x1p85f);
    const auto restored = Select(tiny, units, AsUInt(scaled) - bias);
    return AsFloat(Select(Max(x, y) < UInt(26u << 23), restored, AsUInt(native)));
}

/**
 * @brief Round a potentially subnormal square in units of the smallest binary32 value.
 * @param x Signed coordinate.
 * @param native Original square.
 * @return Nonnegative square with the native policy for NaNs and infinities.
 * @throws std::logic_error For incompatible recordings.
 */
Value Square(Value x, Value native) {
    /*
     * Only the band [2^-75,2^-63) can round to a positive subnormal.
     * Scale each factor separately so the product is already in units.
     */
    const auto bits    = AsUInt(x) & UInt(0x7fffffffu);
    const auto small   = bits < UInt(64u << 23);
    const auto bounded = Select(small, AsFloat(bits), Constant(0));
    const auto value   = Select(bits < UInt(52u << 23), Constant(0), bounded);
    const auto square  = Product({value * 0x1p74f, Constant(0)}, {value * 0x1p75f, Constant(0)});
    return AsFloat(Select(small, RoundUnits(square), AsUInt(native)));
}

/**
 * @brief Restore a signed multiplication or division after normalizing both operands.
 * @param a Left operand.
 * @param b Right operand, positive for division.
 * @param native Native instruction for zero, infinity and NaN rules.
 * @param divide Select division instead of multiplication.
 * @return Result rounded once at the original exponent.
 * @throws std::logic_error For incompatible recordings.
 */
Value Scaled(Value a, Value b, Value native, bool divide) {
    /*
     * The reduced factors lie in [1,2). Keep their remainder through
     * the transition to integer units to prevent double rounding.
     */
    const auto x = AsUInt(a), y = AsUInt(b);
    const auto sign = (x ^ y) & UInt(0x80000000u);
    const auto left = x & UInt(0x7fffffffu), right = y & UInt(0x7fffffffu);
    const auto u = MagnitudeParts(left), v = MagnitudeParts(right);
    const Pair p{u[0], Constant(0)}, q{v[0], Constant(0)};
    const auto fraction = divide ? Quotient(p, q) : Product(p, q);

    /*
     * Two exponents biased by 276 give a combined bias of 552.
     * In subnormal units the multiplier is 2^(exponent-403).
     * Below exponent 400 even the largest fraction rounds to zero.
     */
    const auto exponent = divide ? u[1] + UInt(552) - v[1] : u[1] + v[1];
    const auto field    = (AsUInt(fraction.high_) >> UInt(23)) + exponent;
    const auto scale  = AsFloat((Min(UInt(426), Max(UInt(400), exponent)) - UInt(276)) << UInt(23));
    const auto units  = RoundUnits({fraction.high_ * scale, fraction.low_ * scale});
    const auto normal = AsUInt(fraction.high_) + ((exponent - UInt(552)) << UInt(23));
    const auto inf    = UInt(0x7f800000u);
    const auto finite = Select(field < UInt(553), units, Select(field < UInt(807), normal, inf));

    /*
     * Preserve the recorded NaN payload and invalid-operation result.
     * Multiplying an infinity by a nonzero subnormal still yields infinity.
     */
    const auto small = Min(left, right), large = Max(left, right);
    const auto exceptional = divide ? AsUInt(native)
                                    : Select(
                                          large <= inf,
                                          Select(UInt(0) < small, sign | inf, AsUInt(native)),
                                          AsUInt(native));
    const auto result      = Select(large < inf, sign | finite, exceptional);

    /*
     * A zero numerator over a tiny positive radius is a signed zero
     * even when the device would execute 0/0. Retain native 0/NaN.
     */
    const auto zero =
        divide ? Select(right < UInt(0x800000u), sign, AsUInt(native)) : AsUInt(native);
    return AsFloat(Select(UInt(0) < small, result, zero));
}

}  // namespace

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
Value RestorePolarStep(Op op, Value a, Value b, Value native, bool initial) {
    switch (op) {
    case Op::ADD:
        if (initial) {
            /*
             * Adding zero retains every nonzero finite word, including
             * subnormals. Leave zero signs and NaNs to native accumulation.
             */
            const auto bits = AsUInt(b);
            return AsFloat(Select(
                ((bits & UInt(0x7fffffffu)) - UInt(1)) < UInt(0x7fffffu), bits, AsUInt(native)));
        }
        return Radius(a, b, native);
    case Op::LT:
        /*
         * A strictly positive radius can be subnormal or infinite.
         */
        return (AsUInt(b) - UInt(1)) < UInt(0x7f800000u);
    case Op::MUL: return a.index_ == b.index_ ? Square(a, native) : Scaled(a, b, native, false);
    case Op::DIV: return Scaled(a, b, native, true);
    default:      throw std::logic_error("Unsupported polar derivative step");
    }
}

}  // namespace XOS::Parallix::Detail::Guarded
