/**
 * @file host-double.cc
 * @brief Evaluate one typed binary64 instruction for the interpreter and asm call ABI.
 */

#include "host-double.h"

#include "host-angle.h"
#include "host-gaussian.h"
#include "ir/node.h"

#include <bit>
#include <cmath>
#include <exception>

namespace XOS::Parallix::Detail {
namespace {

/**
 * @brief Execute a validated Warp CPU math operation without widening through binary32.
 * @param op Arithmetic or elementary opcode.
 * @param x First binary64 input.
 * @param y Optional second input, zero if absent.
 * @param z Addend for a fused multiply-add.
 * @return The native double result.
 */
double EvaluateDouble(Op op, double x, double y, double z) noexcept {
    /*
     * Preserve the order of the reference min/max operations. On Arm a
     * signaling NaN quiets on the first step and selects the upper bound
     * on the second, while a quiet NaN selects the lower bound.
     */
    switch (op) {
    case Op::ADD:  return x + y;
    case Op::SUB:  return x - y;
    case Op::MUL:  return x * y;
    case Op::DIV:  return x / y;
    case Op::REM:  return std::fmod(x, y);
    case Op::FMA:  return std::fma(x, y, z);
    case Op::SQRT: return std::sqrt(x);
    case Op::ASIN:
    case Op::ACOS: {
        const double bounded = std::fmin(std::fmax(x, -1.0), 1.0);
        return op == Op::ASIN ? std::asin(bounded) : std::acos(bounded);
    }
    case Op::ERFINV:
    case Op::ERFCINV: return HostInverseError64(x, op == Op::ERFCINV);
    case Op::ATAN:    return std::atan(x);
    case Op::ATAN2:   return std::atan2(x, y);
    case Op::CBRT:    return std::cbrt(x);
    case Op::COS:     return std::cos(x);
    case Op::COSH:    return std::cosh(x);
    case Op::ERF:     return std::erf(x);
    case Op::ERFC:    return std::erfc(x);
    case Op::EXP:     return std::exp(x);
    case Op::LOG:     return std::log(x);
    case Op::LOG10:   return std::log10(x);
    case Op::LOG2:    return std::log2(x);
    case Op::POW:     return std::pow(x, y);
    case Op::SIN:     return std::sin(x);
    case Op::SINH:    return std::sinh(x);
    case Op::TAN:     return std::tan(x);
    case Op::TANH:    return std::tanh(x);
    default:          std::terminate();
    }
}

}  // namespace

/**
 * @brief Evaluate a binary64 call using raw words as required by the asm ABI.
 * @param a First operand bits.
 * @param b Second operand bits or zero for a unary function.
 * @param c Third operand bits for fused multiply-add, zero otherwise.
 * @param operation Validated binary64 opcode.
 * @return Result bits, with no numeric conversion of the payload.
 */
std::uint64_t
HostDouble(std::uint64_t a, std::uint64_t b, std::uint64_t c, std::uint64_t operation) noexcept {
    /*
     * Darwin pairs sine and cosine for rotation kernels. Leave isolated
     * scalar functions on their normal libm paths.
     */
    const auto op = static_cast<Op>(operation & ~kPairedDoubleAngle);
#if defined(__APPLE__)
    if (operation & kPairedDoubleAngle) {
        double sine, cosine;
        __sincos(std::bit_cast<double>(a), &sine, &cosine);
        return std::bit_cast<std::uint64_t>(op == Op::COS ? cosine : sine);
    }
#endif
    const auto result = EvaluateDouble(
        op, std::bit_cast<double>(a), std::bit_cast<double>(b), std::bit_cast<double>(c));
    return std::bit_cast<std::uint64_t>(result);
}

}  // namespace XOS::Parallix::Detail
