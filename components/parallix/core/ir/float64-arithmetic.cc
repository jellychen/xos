/**
 * @file float64-arithmetic.cc
 * @brief Lower IEEE binary64 arithmetic to exact device word operations.
 */

#include "float64-arithmetic.h"

#include "../nodes/integer-access.h"

#include <stdexcept>
#include <utility>

namespace XOS::Parallix::Detail {
namespace {

/**
 * @brief Use an extended unsigned exponent so products and quotients cannot wrap below zero.
 */
constexpr unsigned kBias = 3071;

/**
 * @brief Extended exponent of the smallest normal binary64 value.
 */
constexpr unsigned kMinimum = kBias - 1022;

/**
 * @brief Extended exponent immediately above the largest finite binary64 value.
 */
constexpr unsigned kOverflow = kBias + 1024;

/**
 * @brief Join two unsigned graph words as an integer.
 * @param low Least significant word.
 * @param high Most significant word.
 * @return Portable unsigned 64-bit handle.
 * @throws std::logic_error For invalid word types or scope.
 */
Value Join(Value low, Value high) {
    return Integer(IntegerType::U64, low, high);
}

/**
 * @brief Zero extend a graph word.
 * @param word Unsigned scalar.
 * @return Unsigned word pair.
 * @throws std::logic_error For an invalid word or scope.
 */
Value Wide(Value word) {
    return Join(word, UInt(0));
}

/**
 * @brief Record an unsigned literal pair.
 * @param value Literal bits.
 * @return Unsigned word pair.
 * @throws std::logic_error Outside a recording.
 */
Value Bits(std::uint64_t value) {
    return Integer(IntegerType::U64, value);
}

/**
 * @brief Materialize one predicate as a carry.
 * @param predicate Device comparison.
 * @return Zero or one.
 * @throws std::logic_error For an invalid predicate or scope.
 */
Value Flag(Value predicate) {
    return Select(predicate, UInt(1), UInt(0));
}

/**
 * @brief Shift a pair left by a fixed subword amount.
 * @param value Unsigned pair.
 * @param shift Static count from one through 31.
 * @return Shifted integer.
 * @throws std::logic_error For invalid operands.
 */
Value Left(Value value, unsigned shift) {
    const auto low = LowWord(value), high = HighWord(value);
    return Join(low << UInt(shift), (high << UInt(shift)) | (low >> UInt(32 - shift)));
}

/**
 * @brief Shift a pair right by a fixed subword amount.
 * @param value Unsigned pair.
 * @param shift Static count from one through 31.
 * @return Shifted integer.
 * @throws std::logic_error For invalid operands.
 */
Value Right(Value value, unsigned shift) {
    const auto low = LowWord(value), high = HighWord(value);
    return Join((low >> UInt(shift)) | (high << UInt(32 - shift)), high >> UInt(shift));
}

/**
 * @brief Find the highest set bit using only comparisons and fixed shifts.
 * @param bits Unsigned word pair.
 * @return Zero-based bit index, zero for a zero input.
 * @throws std::logic_error For invalid operands.
 */
Value Top(Value bits) {
    const auto high   = HighWord(bits);
    const auto upper  = UInt(0) < high;
    auto       word   = Select(upper, high, LowWord(bits));
    auto       offset = Select(upper, UInt(32), UInt(0));
    for (unsigned shift = 16; shift; shift >>= 1) {
        const auto part = word >> UInt(shift);
        const auto used = UInt(0) < part;
        offset          = offset + Select(used, UInt(shift), UInt(0));
        word            = Select(used, part, word);
    }
    return offset;
}

/**
 * @brief Shift while preserving the presence of any discarded one bit.
 * @param value Unsigned pair.
 * @param shift Unsigned count, possibly larger than the entire significand.
 * @return Shifted integer with all discarded bits folded into bit zero.
 * @throws std::logic_error For invalid operands.
 */
Value Sticky(Value value, Value shift) {
    const auto amount = Wide(shift);
    const auto kept   = Select(shift < UInt(64), value >> amount, Bits(0));
    const auto lost   = IntegerTruth(value ^ (kept << amount));
    return Join(LowWord(kept) | Flag(lost), HighWord(kept));
}

/**
 * @brief Drop guard, round and sticky bits with one nearest-even rounding.
 * @param value Significand with three extra low bits.
 * @return Rounded significand including any carry.
 * @throws std::logic_error For invalid operands.
 */
Value RoundEven(Value value) {
    const auto low  = LowWord(value);
    const auto tail = (low & UInt(7)) + ((low >> UInt(3)) & UInt(1));
    return Right(value, 3) + Wide(Flag(UInt(4) < tail));
}

/**
 * @brief Assemble a finite result, rounding only after subnormal alignment.
 * @param value Extended significand with leading bit at 55 or zero.
 * @param exponent Extended biased exponent.
 * @param sign Sign bit in high-word position.
 * @return Binary64 encoding including zero, underflow and overflow.
 * @throws std::logic_error For invalid operands.
 */
Value Finish(Value value, Value exponent, Value sign) {
    const auto scale   = Max(exponent, UInt(kMinimum));
    const auto rounded = RoundEven(Sticky(value, scale - exponent));
    /*
     * Start one binade below the nominal exponent. The explicit leading bit
     * supplies the missing unit and can carry into the next binade.
     */
    const auto field   = (scale - UInt(kMinimum)) << UInt(20);
    const auto normal  = Join(LowWord(rounded), field + HighWord(rounded));
    const auto nonzero = Select(exponent < UInt(kOverflow), normal, Bits(0x7ff0000000000000ull));
    const auto body    = Select(IntegerTruth(value), nonzero, Bits(0));
    return Join(LowWord(body), HighWord(body) | sign);
}

/**
 * @brief Normalize a nonnegative magnitude after alignment or cancellation.
 * @param value At most 57 bits including three low rounding bits.
 * @param exponent Extended biased exponent corresponding to bit 55.
 * @param sign High-word sign mask.
 * @return Rounded binary64 encoding.
 * @throws std::logic_error For invalid operands.
 */
Value Normalize(Value value, Value exponent, Value sign) {
    const auto carry   = UInt(1u << 24) <= HighWord(value);
    const auto shorter = Join(
        (LowWord(value) >> UInt(1)) | (HighWord(value) << UInt(31)) | (LowWord(value) & UInt(1)),
        HighWord(value) >> UInt(1));
    const auto leading = UInt(55) - Top(value);
    return Finish(
        Select(carry, shorter, value << Wide(leading)),
        Select(carry, exponent + UInt(1), exponent - leading),
        sign);
}

/**
 * @brief Decode an operand into finite arithmetic fields and special classifications.
 */
struct Operand {
    /**
     * @brief Sign-free ordered encoding.
     */
    Value magnitude_;

    /**
     * @brief Sign bit in high-word position.
     */
    Value sign_;

    /**
     * @brief Extended biased exponent.
     */
    Value exponent_;

    /**
     * @brief Explicit significand at bit 52, including the implicit leading bit.
     */
    Value significand_;

    /**
     * @brief Magnitude is zero.
     */
    Value zero_;

    /**
     * @brief Magnitude is infinity.
     */
    Value infinite_;
};

/**
 * @brief Decode one operand, normalizing subnormals for products and quotients.
 * @param bits Source encoding.
 * @param normalize Restore the leading bit even for nonzero subnormals.
 * @return Unpacked arithmetic fields.
 * @throws std::logic_error For invalid operands.
 */
Operand Decode(Value bits, bool normalize) {
    const auto low = LowWord(bits), high = HighWord(bits);
    const auto sign     = high & UInt(0x80000000u);
    const auto mag      = Join(low, high ^ sign);
    const auto field    = HighWord(mag) >> UInt(20);
    auto       exponent = Max(field, UInt(1)) + UInt(kBias - 1023);
    const auto hidden   = Select(UInt(0) < field, UInt(1u << 20), UInt(0));
    auto       sig      = Join(low, (high & UInt(0xfffff)) | hidden);
    if (normalize) {
        const auto shift = UInt(52) - Top(sig);
        sig              = sig << Wide(shift);
        exponent         = exponent - shift;
    }
    return {mag, sign, exponent, sig, mag < Bits(1), (mag ^ Bits(0x7ff0000000000000ull)) < Bits(1)};
}

/**
 * @brief Select, quiet and propagate exceptional payloads from a binary operation.
 * @param a Left original encoding.
 * @param b Right original encoding.
 * @param result Arithmetic result before NaN propagation.
 * @return Quieted signaling payload first, otherwise the first quiet payload or result.
 * @throws std::logic_error For invalid operands.
 */
Value Propagate(Value a, Value b, Value result) {
    const auto infinity = Bits(0x7ff0000000000000ull), mask = Bits(0x7fffffffffffffffull);
    const auto left = infinity < (a & mask), right = infinity < (b & mask);
    const auto quiet     = Bits(0x8000000000000ull);
    const auto first     = Select(left, a | quiet, Select(right, b | quiet, result));
    const auto signaling = [&](Value x, Value nan) {
        return Select(nan, HighWord(x) & UInt(0x80000), UInt(1)) < UInt(1);
    };
    return Select(signaling(a, left), a | quiet, Select(signaling(b, right), b | quiet, first));
}

/**
 * @brief Align a smaller operand with a sticky bit before a signed sum.
 * @param x First decoded operand.
 * @param y Second decoded operand.
 * @param subtract Invert the second sign for subtraction.
 * @return Rounded sum or difference before payload propagation.
 * @throws std::logic_error For invalid operands.
 */
Value Add(const Operand& x, const Operand& y, bool subtract) {
    const auto swap      = x.magnitude_ < y.magnitude_;
    const auto ys        = subtract ? y.sign_ ^ UInt(0x80000000u) : y.sign_;
    const auto sign      = Select(swap, ys, x.sign_);
    const auto different = UInt(0) < (x.sign_ ^ ys);
    const auto exponent  = Select(swap, y.exponent_, x.exponent_);
    const auto shift     = exponent - Select(swap, x.exponent_, y.exponent_);
    const auto large     = Left(Select(swap, y.significand_, x.significand_), 3);
    const auto small     = Sticky(Left(Select(swap, x.significand_, y.significand_), 3), shift);
    const auto sum       = Select(different, large - small, large + small);
    const auto zeroSign  = Select(different, UInt(0), sign);
    const auto finite    = Normalize(sum, exponent, Select(IntegerTruth(sum), sign, zeroSign));
    const auto both      = Flag(x.infinite_) & Flag(y.infinite_);
    const auto invalid   = UInt(0) < (both & Flag(different));
    const auto infinite  = Join(UInt(0), sign | UInt(0x7ff00000));
    return Select(
        invalid,
        Bits(0x7ff8000000000000ull),
        Select(UInt(0) < (Flag(x.infinite_) | Flag(y.infinite_)), infinite, finite));
}

/**
 * @brief Split the exact significand product at bit 52 for both multiply and fused multiply-add.
 * @param x Normalized first operand.
 * @param y Normalized second operand.
 * @return Top 54 bits followed by the unrounded bottom 52 bits.
 * @throws std::logic_error For invalid operands.
 */
std::pair<Value, Value> Product(const Operand& x, const Operand& y) {
    /*
     * Two 26-bit low limbs keep the cross products and carry in 54 bits.
     */
    const auto mask = Bits((1u << 26) - 1);
    const auto xl = x.significand_ & mask, xh = Right(x.significand_, 26);
    const auto yl = y.significand_ & mask, yh = Right(y.significand_, 26);
    const auto bottom = xl * yl;
    const auto middle = xl * yh + xh * yl + Right(bottom, 26);
    const auto top    = xh * yh + Right(middle, 26);
    const auto lower  = Left(middle & mask, 26) | (bottom & mask);
    return {top, lower};
}

/**
 * @brief Multiply two explicit 53-bit significands without truncating the 106-bit product.
 * @param x Normalized first operand.
 * @param y Normalized second operand.
 * @return Rounded product before payload propagation.
 * @throws std::logic_error For invalid operands.
 */
Value Multiply(const Operand& x, const Operand& y) {
    const auto [top, lower] = Product(x, y);
    const auto tail         = Sticky(lower, UInt(49));
    const auto sig          = Left(top, 3) | tail;
    const auto sign         = x.sign_ ^ y.sign_;
    const auto product      = Normalize(sig, x.exponent_ + y.exponent_ - UInt(kBias), sign);
    const auto infinite     = UInt(0) < (Flag(x.infinite_) | Flag(y.infinite_));
    const auto zero         = UInt(0) < (Flag(x.zero_) | Flag(y.zero_));
    return Select(
        infinite,
        Select(zero, Bits(0x7ff8000000000000ull), Join(UInt(0), sign | UInt(0x7ff00000))),
        product);
}

/**
 * @brief Generate quotient digits until guard and round are known.
 * @param x Normalized dividend.
 * @param y Normalized divisor.
 * @return Rounded quotient before payload propagation.
 * @throws std::logic_error For invalid operands.
 */
Value Divide(const Operand& x, const Operand& y) {
    const auto small     = x.significand_ < y.significand_;
    const auto dividend  = Select(small, Left(x.significand_, 1), x.significand_);
    const auto remainder = Local(dividend - y.significand_);
    const auto quotient  = Local(Bits(1));
    ForRange(UInt(54), [&](Value) {
        const auto twice = Left(remainder.Get(), 1);
        const auto take  = y.significand_ <= twice;
        remainder.Set(Select(take, twice - y.significand_, twice));
        quotient.Set(Left(quotient.Get(), 1) | Wide(Flag(take)));
    });
    const auto sig      = Left(quotient.Get(), 1) | Wide(Flag(IntegerTruth(remainder.Get())));
    const auto exponent = x.exponent_ + UInt(kBias) - y.exponent_ - Flag(small);
    const auto sign     = x.sign_ ^ y.sign_;
    const auto finite   = Finish(sig, exponent, sign);
    const auto infinite = UInt(0) < (Flag(x.infinite_) | Flag(y.zero_));
    const auto zero     = UInt(0) < (Flag(x.zero_) | Flag(y.infinite_));
    return Select(
        infinite,
        Select(zero, Bits(0x7ff8000000000000ull), Join(UInt(0), sign | UInt(0x7ff00000))),
        Select(zero, Join(UInt(0), sign), finite));
}

/**
 * @brief Compute a truncated remainder by reducing one binary digit per step.
 * @param a Original dividend bits.
 * @param x Normalized dividend.
 * @param y Normalized divisor.
 * @return Remainder retaining the sign of the dividend.
 * @throws std::logic_error For invalid operands.
 */
Value Remainder(Value a, const Operand& x, const Operand& y) {
    const auto smaller   = x.magnitude_ < y.magnitude_;
    const auto invalid   = UInt(0) < (Flag(x.infinite_) | Flag(y.zero_));
    const auto steps     = Select(smaller, UInt(0), x.exponent_ - y.exponent_);
    const auto remainder = Local(x.significand_);
    const auto reduce    = [&](Value bits) {
        return Select(y.significand_ <= bits, bits - y.significand_, bits);
    };
    /*
     * Bound every loop, including an eagerly evaluated NaN or invalid lane.
     */
    ForRange(
        Min(steps, UInt(2097)), [&](Value) { remainder.Set(Left(reduce(remainder.Get()), 1)); });
    const auto result = Normalize(Left(reduce(remainder.Get()), 3), y.exponent_, x.sign_);
    return Select(invalid, Bits(0x7ff8000000000000ull), Select(smaller, a, result));
}

}  // namespace

/**
 * @brief Evaluate one binary64 arithmetic instruction on unsigned word pairs.
 * @param op Add, subtract, multiply, divide or truncated remainder.
 * @param a First raw encoding.
 * @param b Second raw encoding.
 * @return Raw binary64 encoding.
 * @throws std::logic_error For an unsupported opcode or invalid values.
 */
Value Binary64Arithmetic(Op op, Value a, Value b) {
    const bool align = op == Op::ADD || op == Op::SUB;
    const auto x = Decode(a, !align), y = Decode(b, !align);
    Value      result{};
    switch (op) {
    case Op::ADD:
    case Op::SUB: result = Add(x, y, op == Op::SUB); break;
    case Op::MUL: result = Multiply(x, y); break;
    case Op::DIV: result = Divide(x, y); break;
    case Op::REM: result = Remainder(a, x, y); break;
    default:      throw std::logic_error("Unsupported binary64 arithmetic operation");
    }
    return Propagate(a, b, result);
}

/**
 * @brief Compute a fused product and sum with one rounding after cancellation.
 * @param a First binary64 multiplicand.
 * @param b Second binary64 multiplicand.
 * @param c Binary64 addend.
 * @return Raw fused result in low-word-first representation.
 * @throws std::logic_error For invalid operands.
 */
Value Binary64Fma(Value a, Value b, Value c) {
    const auto x = Decode(a, true), y = Decode(b, true), z = Decode(c, true);
    const auto [top, lower] = Product(x, y);
    const auto zero         = Bits(0);
    const auto sign         = x.sign_ ^ y.sign_;
    const auto empty        = Flag(x.zero_) | Flag(y.zero_);

    /*
     * Normalize both terms to bit 125. Keep all 106 product bits so an
     * almost equal addend may cancel the entire upper limb.
     */
    const auto carry = UInt(1u << 21) <= HighWord(top);
    const auto ph =
        Select(carry, Left(top, 8) | (lower >> Bits(44)), Left(top, 9) | (lower >> Bits(43)));
    const auto pl = Select(carry, Left(lower, 20), Left(lower, 21));
    const auto ch = Left(z.significand_, 9);
    const auto pe =
        Select(empty < UInt(1), x.exponent_ + y.exponent_ - UInt(kBias) + Flag(carry), UInt(0));
    const auto ce   = Select(z.zero_, UInt(0), z.exponent_);
    const auto swap = UInt(0) < Select(pe < ce, UInt(1), Select(ce < pe, UInt(0), Flag(ph < ch)));
    const auto high = Select(swap, ch, ph), low = Select(swap, zero, pl);
    const auto otherHigh = Select(swap, ph, ch), otherLow = Select(swap, pl, zero);
    const auto exponent = Select(swap, ce, pe), gap = exponent - Select(swap, pe, ce);
    const auto shortShift  = gap < UInt(64);
    const auto shiftedHigh = Select(shortShift, otherHigh >> Wide(gap), zero);
    const auto bridge      = Select(gap < UInt(1), zero, otherHigh << Wide(UInt(64) - gap));
    const auto far         = Sticky(otherHigh, gap - UInt(64)) | Wide(Flag(IntegerTruth(otherLow)));
    const auto shiftedLow  = Select(shortShift, bridge | Sticky(otherLow, gap), far);

    /*
     * The leading term is at least as large as the aligned operand.
     * A lost low bit is jammed only where cancellation cannot expose it.
     */
    const auto subtract = UInt(0) < (sign ^ z.sign_);
    const auto sum      = low + shiftedLow;
    const auto tail     = Select(subtract, low - shiftedLow, sum);
    const auto head     = Select(
        subtract,
        high - shiftedHigh - Wide(Flag(low < shiftedLow)),
        high + shiftedHigh + Wide(Flag(sum < low)));
    const auto upper   = IntegerTruth(head);
    const auto word    = Select(upper, head, tail);
    const auto count   = UInt(63) - Top(word);
    const auto rest    = Select(upper, tail, zero);
    const auto splice  = Select(count < UInt(1), zero, rest >> Wide(UInt(64) - count));
    const auto leading = (word << Wide(count)) | splice;
    const auto normalized =
        Sticky(leading, UInt(8)) | Wide(Flag(IntegerTruth(rest << Wide(count))));
    const auto field      = exponent + UInt(2) - count - Select(upper, UInt(0), UInt(64));
    const auto resultSign = Select(IntegerTruth(word), Select(swap, z.sign_, sign), sign & z.sign_);
    const auto finite     = Finish(normalized, field, resultSign);

    /*
     * The reference CPU checks signaling NaNs in addend-first order.
     * Infinity times zero overrides a quiet addend payload. Quieting a
     * product operand early would incorrectly give the addend priority.
     */
    const auto inf      = Flag(x.infinite_) | Flag(y.infinite_);
    const auto invalid  = UInt(0) < (inf & (empty | (Flag(z.infinite_) & Flag(subtract))));
    const auto infinite = Join(UInt(0), sign | UInt(0x7ff00000));
    const auto result   = Select(
        invalid,
        Bits(0x7ff8000000000000ull),
        Select(UInt(0) < inf, infinite, Select(z.infinite_, c, finite)));
    const auto infinity  = Bits(0x7ff0000000000000ull);
    const auto quiet     = Bits(0x8000000000000ull);
    const auto signaling = [&](Value magnitude) {
        return UInt(0) <
               Select(infinity < magnitude, Flag(magnitude < (infinity | quiet)), UInt(0));
    };
    const auto payload = Select(
        infinity < z.magnitude_,
        c | quiet,
        Select(
            infinity < x.magnitude_,
            a | quiet,
            Select(infinity < y.magnitude_, b | quiet, result)));
    const auto fallback = Select(UInt(0) < (inf & empty), Bits(0x7ff8000000000000ull), payload);
    return Select(
        signaling(z.magnitude_),
        c | quiet,
        Select(
            signaling(x.magnitude_),
            a | quiet,
            Select(signaling(y.magnitude_), b | quiet, fallback)));
}

/**
 * @brief Extract a binary64 square root one pair of input bits at a time.
 * @param bits Raw operand bits.
 * @return Correctly rounded root preserving signed zeros and NaN payloads.
 * @throws std::logic_error For invalid operands.
 */
Value Binary64Root(Value bits) {
    const auto x      = Decode(bits, true);
    const auto odd    = (x.exponent_ ^ UInt(kBias)) & UInt(1);
    const auto scaled = Select(odd < UInt(1), x.significand_, Left(x.significand_, 1));
    const auto source = Local(Left(scaled, 10));
    const auto root = Local(Bits(0)), remainder = Local(Bits(0));
    ForRange(UInt(54), [&](Value) {
        const auto digits = source.Get(), prefix = root.Get();
        const auto next  = Left(remainder.Get(), 2) | Wide(HighWord(digits) >> UInt(30));
        const auto trial = Left(prefix, 2) | Bits(1);
        const auto take  = trial <= next;
        remainder.Set(Select(take, next - trial, next));
        root.Set(Left(prefix, 1) | Wide(Flag(take)));
        source.Set(Left(digits, 2));
    });
    const auto sig          = Left(root.Get(), 2) | Wide(Flag(IntegerTruth(remainder.Get())));
    const auto exponent     = (x.exponent_ + UInt(kBias)) >> UInt(1);
    const auto result       = Finish(sig, exponent, UInt(0));
    const auto positive     = Select(x.infinite_, bits, result);
    const auto signedResult = Select(x.sign_ < UInt(1), positive, Bits(0x7ff8000000000000ull));
    return Propagate(bits, bits, Select(x.zero_, bits, signedResult));
}

/**
 * @brief Widen a binary32 encoding exactly, including subnormals.
 * @param bits Raw binary32 encoding.
 * @return Binary64 word pair.
 * @throws std::logic_error For invalid operands.
 */
Value Binary64Widen(Value bits) {
    const auto magnitude = bits & UInt(0x7fffffffu), sign = bits ^ magnitude;
    const auto field = magnitude >> UInt(23), fraction = magnitude & UInt(0x7fffff);
    const auto shift    = Select(field < UInt(1), UInt(23) - Top(Wide(fraction)), UInt(0));
    const auto exponent = Max(field, UInt(1)) + UInt(896) - shift;
    const auto aligned  = (fraction << shift) & UInt(0x7fffff);
    const auto special  = Select(UInt(0) < fraction, UInt(0x7ff80000), UInt(0x7ff00000));
    const auto header   = Select(field < UInt(255), exponent << UInt(20), special);
    const auto high     = Select(magnitude < UInt(1), UInt(0), header | (aligned >> UInt(3)));
    return Join(aligned << UInt(29), high | sign);
}

/**
 * @brief Round binary64 bits to binary32 without an intermediate floating-point conversion.
 * @param bits Source binary64 bits.
 * @return Raw binary32 word with ties rounded to even.
 * @throws std::logic_error For invalid operands.
 */
Value Binary64Narrow(Value bits) {
    const auto x       = Decode(bits, false);
    const auto scale   = Max(x.exponent_, UInt(kBias - 126));
    const auto rounded = RoundEven(Sticky(x.significand_, scale - x.exponent_ + UInt(26)));
    const auto field   = (scale - UInt(kBias - 126)) << UInt(23);
    const auto finite =
        Select(scale < UInt(kBias + 128), field + LowWord(rounded), UInt(0x7f800000));
    const auto payload = (HighWord(bits) << UInt(3)) | (LowWord(bits) >> UInt(29));
    const auto nan     = UInt(0x7fc00000) | (payload & UInt(0x7fffff));
    return x.sign_ | Select(Bits(0x7ff0000000000000ull) < x.magnitude_, nan, finite);
}

/**
 * @brief Convert an unsigned magnitude to binary64, with one final rounding.
 * @param magnitude Absolute integer value.
 * @param sign IEEE sign in bit 31 of the high word.
 * @return Encoded binary64 value.
 * @throws std::logic_error For invalid operands.
 */
Value Binary64Integer(Value magnitude, Value sign) {
    const auto top     = Top(magnitude);
    const auto scale   = Max(top, UInt(55));
    const auto aligned = Sticky(magnitude, scale - UInt(55)) << Wide(scale - top);
    return Finish(aligned, top + UInt(kBias), sign);
}

}  // namespace XOS::Parallix::Detail
