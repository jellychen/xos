/**
 * @file atomic-float16.cc
 * @brief Preserve Warp CPU rounding and exceptional values in narrow atomic reductions.
 */

#include "atomic-float16.h"

#include "float16.h"

namespace XOS::Parallix::Detail {
namespace {

/**
 * @brief Add two finite BF16 encodings without using subnormal hardware arithmetic.
 * @param a Original destination bits.
 * @param b Operand bits including the effective sign for subtraction.
 * @return Low sixteen bits rounded to nearest with ties to even.
 * @throws std::logic_error For invalid graph operands.
 */
Value BFloatSum(Value a, Value b) {
    /*
     * A subnormal uses the first normal exponent but lacks the implicit bit.
     * Retain ten alignment bits. Beyond that distance the smaller term is
     * below a quarter ulp even at a power-of-two boundary.
     */
    const auto sign = UInt(0x8000), mask = UInt(0x7fff);
    const auto left = a & mask, right = b & mask;
    const auto exponent = Max(UInt(1), Max(left, right) >> UInt(7));
    const auto align    = [&](Value bits) {
        const auto field    = (bits & mask) >> UInt(7);
        const auto delta    = exponent - Max(field, UInt(1));
        const auto mantissa = (bits & UInt(127)) | Select(field < UInt(1), UInt(0), UInt(128));
        const auto scaled   = (mantissa << UInt(10)) >> Min(delta, UInt(10));
        const auto term     = Select(delta < UInt(11), scaled, UInt(0));
        return Select(bits < sign, term, UInt(0) - term);
    };

    /*
     * The signed accumulator contains at most 19 magnitude bits. The
     * conversion is exact. Restore the binary exponent before rounding.
     */
    const auto sum       = align(a) + align(b);
    const auto positive  = sum < UInt(0x80000000u);
    const auto magnitude = Select(positive, sum, UInt(0) - sum);
    const auto raw       = AsUInt(Float(magnitude)) + ((exponent - UInt(144)) << UInt(23));
    const auto high      = raw >> UInt(16);
    const auto normal    = Min(UInt(0x7f80), (raw + UInt(32767) + (high & UInt(1))) >> UInt(16));

    /*
     * Cancellation can expose a subnormal only within the first eight
     * exponents. In this region all significands are exact multiples of
     * the smallest subnormal. A negative zero requires two negative zeros.
     */
    const auto small = magnitude >> ((UInt(11) - exponent) & UInt(31));
    const auto payload =
        Select(exponent < UInt(9), Select(small < UInt(128), small, normal), normal);
    const auto zeroSign   = a & b & sign;
    const auto signedBits = Select(positive, UInt(0), sign) | payload;
    return Select(magnitude < UInt(1), zeroSign, signedBits);
}

/**
 * @brief Choose the payload returned by the Warp CPU sum for a pair containing NaNs.
 * @param first Preferred operand for matching NaN classes.
 * @param second Other operand in the addition.
 * @param limit Positive infinity encoding.
 * @param quiet Quiet bit of this format.
 * @return Selected payload with the quiet bit set.
 * @throws std::logic_error For invalid graph operands.
 */
Value SumNan(Value first, Value second, Value limit, Value quiet) {
    /*
     * A signaling NaN takes priority over a quiet NaN. In a tie the
     * preferred operand depends on the underlying CPU add or subtract.
     */
    const auto a = first & UInt(0x7fff), b = second & UInt(0x7fff);
    const auto preferSecond = Select(b < limit + quiet, second, first);
    const auto both         = Select(a < limit + quiet, first, preferSecond);
    return Select(a <= limit, second, Select(b <= limit, first, both)) | quiet;
}

}  // namespace

/**
 * @brief Compute a narrow reduction in one CAS attempt using the original payloads.
 * @param op Validated addition, subtraction or BF16 extremum.
 * @param type F16 or BF16 destination.
 * @param old Typed snapshot of the current slot.
 * @param value Matching incoming scalar.
 * @return Typed replacement for the low sixteen bits.
 * @throws std::logic_error For invalid scalar snapshots or scope.
 */
Value AtomicFloat16(AtomicOp op, ScalarType type, Value old, Value value) {
    const bool bf = type == ScalarType::BF16;
    const auto a = Bits16(old), b = Bits16(value);
    const auto limit = UInt(bf ? 0x7f80 : 0x7c00);
    const auto left = a & UInt(0x7fff), right = b & UInt(0x7fff);
    if (op == AtomicOp::MIN || op == AtomicOp::MAX) {
        /*
         * Preserve the original encoding on ties, including either zero
         * and pairs of NaNs. A single NaN loses to a number.
         */
        const auto wins = op == AtomicOp::MIN ? old <= value : value <= old;
        return Select(wins, old, Select(limit < right, old, value));
    }

    /*
     * Warp lowers BF16 subtraction by negating the second operand before
     * addition. FP16 uses a binary32 subtraction. A finite binary16 sum
     * cannot produce a nonzero subnormal binary32 result.
     */
    const bool sub    = op == AtomicOp::SUB;
    const auto rhs    = sub ? b ^ UInt(0x8000) : b;
    const auto quiet  = UInt(bf ? 64 : 512);
    const auto nan    = bf    ? SumNan(rhs, a, limit, quiet)
                        : sub ? SumNan(a, b, limit, quiet)
                              : SumNan(b, a, limit, quiet);
    const auto finite = bf ? BFloatSum(a, rhs) : Bits16(sub ? old - value : old + value);

    /*
     * Opposite infinities produce a positive canonical quiet NaN. Neither
     * the underlying compiler nor the device gets to choose a payload.
     */
    const auto opposite = UInt(0x7fff) < (a ^ rhs);
    const auto infinity =
        Select(left < limit, rhs, Select(right < limit, a, Select(opposite, limit | quiet, a)));
    const auto largest = Max(left, right);
    const auto bits    = Select(largest < limit, finite, Select(limit < largest, nan, infinity));
    return bf ? AsBFloat16(bits) : AsFloat16(bits);
}

}  // namespace XOS::Parallix::Detail
