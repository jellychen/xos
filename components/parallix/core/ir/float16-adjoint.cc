/**
 * @file float16-adjoint.cc
 * @brief Build typed reverse-mode expressions while retaining intermediate rounding.
 */

#include "float16-adjoint.h"

#include "../nodes/float16-access.h"
#include "../nodes/scalar.h"

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace XOS::Parallix::Detail {

/**
 * @brief Form partial contributions using the precision of the original operation.
 * @param seed Output cotangent in the result format.
 * @return Contributions in argument order. An empty handle stops propagation.
 * @throws std::logic_error For unsupported operations or invalid recording scopes.
 */
std::array<Value, 3> Float16Adjoint::Evaluate(Value seed) const {
    /*
     * A cast reverses direction. A bit reinterpretation has no tape entry.
     * Keep constants lazy so an addition never expands an unused conversion.
     */
    const auto a = args_[0], b = args_[1], y = result_;
    const auto scalar = [&](float x) { return FloatLike(seed, x); };
    switch (op_) {
    case Op::CAST: return {IsFloat16(a) ? NarrowLike(a, seed) : Float(seed)};
    case Op::ADD:  return {seed, seed};
    case Op::SUB:  return {seed, -seed};
    case Op::MUL:  return {b * seed, a * seed};
    case Op::DIV:  return {seed / b, -(seed * y / b)};
    case Op::NEG:  return {-seed};
    case Op::REM:  return {seed};
    case Op::ABS:  return {Select(a < scalar(0), -seed, seed)};
    case Op::SIN:  return {Cos(a) * seed};
    case Op::COS:  return {-(Sin(a) * seed)};
    case Op::TAN:  {
        const auto c    = Cos(a);
        const auto zero = scalar(0), one = scalar(1);
        const auto empty = (Bits16(c) & UInt(0x7fff)) < UInt(1);
        return {Select(empty, zero, one / Select(empty, one, c * c) * seed)};
    }
    case Op::EXP:  return {y * seed};
    case Op::LOG:  return {scalar(1) / a * seed};
    case Op::LOG2: {
        const auto one = scalar(1);
        return {one / a * (one / Log(scalar(2))) * seed};
    }
    case Op::SQRT: return {scalar(0.5f) * (scalar(1) / y) * seed};
    case Op::CBRT: {
        const auto one = scalar(1);
        return {one / scalar(3) * (one / (y * y)) * seed};
    }
    case Op::ASIN:
    case Op::ACOS: {
        /*
         * The unchecked Warp adjoint contributes nothing at either
         * endpoint and outside the open interval, including NaN inputs.
         */
        const auto one = scalar(1), zero = scalar(0);
        const auto radicand = one - a * a;
        const auto valid    = zero < radicand;
        const auto partial  = one / Sqrt(Select(valid, radicand, one)) * seed;
        return {Select(valid, op_ == Op::ASIN ? partial : -partial, zero)};
    }
    case Op::ATAN:
    case Op::ATAN2: {
        /*
         * Warp widens binary16 squared magnitudes to avoid overflow.
         * Bfloat16 retains its own intermediate rounding throughout.
         */
        const bool wide = IsBinary16(a);
        const auto x = wide ? Float(a) : a, g = wide ? Float(seed) : seed;
        const auto finish = [&](Value v) { return wide ? NarrowLike(a, v) : v; };
        if (op_ == Op::ATAN) {
            return {finish(g / (x * x + FloatLike(x, 1)))};
        }
        const auto z    = wide ? Float(b) : b;
        const auto d    = z * z + x * x;
        const auto zero = FloatLike(x, 0), valid = zero < d;
        const auto divisor = Select(valid, d, FloatLike(x, 1));
        return {
            finish(Select(valid, z / divisor * g, zero)),
            -finish(Select(valid, x / divisor * g, zero))};
    }
    case Op::SINH:    return {Cosh(a) * seed};
    case Op::COSH:    return {Sinh(a) * seed};
    case Op::TANH:    return {(scalar(1) - y * y) * seed};
    case Op::POW:     return {b * Pow(a, b - scalar(1)) * seed, Log(a) * y * seed};
    case Op::ERF:
    case Op::ERFC:
    case Op::ERFINV:
    case Op::ERFCINV: {
        /*
         * Evaluate the density in binary32, narrowing before applying the seed.
         */
        const bool inverse = op_ == Op::ERFINV || op_ == Op::ERFCINV;
        const auto x       = Float(inverse ? y : a);
        const auto weight  = inverse ? std::sqrt(std::numbers::pi_v<float>) * 0.5f
                                     : 2.0f * std::numbers::inv_sqrtpi_v<float>;
        const auto partial = NarrowLike(a, weight * Exp(inverse ? x * x : -x * x)) * seed;
        return {op_ == Op::ERFC || op_ == Op::ERFCINV ? -partial : partial};
    }
    case Op::MIN:
    case Op::MAX: {
        /*
         * Select the right input for equal operands, including opposite zero signs.
         */
        const auto zero   = scalar(0);
        const auto better = op_ == Op::MIN ? a < b : b < a;
        const auto left =
            Select(IsNan(a), zero, Select(IsNan(b), seed, Select(better, seed, zero)));
        const auto right =
            Select(IsNan(a), seed, Select(IsNan(b), zero, Select(better, zero, seed)));
        return {left, right};
    }
    case Op::SELECT: {
        const auto zero = scalar(0);
        return {Value{}, Select(a, seed, zero), Select(a, zero, seed)};
    }
    case Op::CEIL:
    case Op::FLOOR:
    case Op::TRUNC: return {};
    default:        throw std::logic_error("No narrow derivative for this operation");
    }
}

}  // namespace XOS::Parallix::Detail
