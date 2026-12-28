/**
 * @file integer.cc
 * @brief Lower fixed-width integer expressions to portable unsigned word operations.
 */

#include "integer.h"

#include "integer-access.h"
#include "linear-access.h"
#include "linear.h"
#include "../ir/recording.h"

#include <stdexcept>
#include <utility>

namespace XOS::Parallix {
namespace {

/**
 * @brief Bind a type to one or two u32 definitions in the active recording.
 */
struct Parts {
    /**
     * @brief Width and signed interpretation of the bit pattern.
     */
    IntegerType type_;

    /**
     * @brief Least significant word with unused high bits cleared.
     */
    Value low_;

    /**
     * @brief Most significant word, present only at width 64.
     */
    Value high_{};
};

/**
 * @brief Identify the two types requiring a word pair.
 * @param type Integer representation.
 * @return True for either 64-bit type.
 */
bool Wide(IntegerType type) noexcept {
    return type == IntegerType::I64 || type == IntegerType::U64;
}

/**
 * @brief Obtain the sign bit in the most significant storage word.
 * @param type Integer representation.
 * @return Zero for unsigned words or the two's-complement sign mask.
 * @throws std::invalid_argument For an unknown type.
 */
std::uint32_t SignMask(IntegerType type) {
    switch (type) {
    case IntegerType::I8:  return 0x80;
    case IntegerType::I16: return 0x8000;
    case IntegerType::I32:
    case IntegerType::I64: return 0x80000000u;
    case IntegerType::U8:
    case IntegerType::U16:
    case IntegerType::U32:
    case IntegerType::U64: return 0;
    }
    throw std::invalid_argument("Unknown integer type");
}

/**
 * @brief Mask unused bits after each narrowing operation.
 * @param type Destination integer representation.
 * @return Mask for the low word.
 * @throws std::invalid_argument For an unknown type.
 */
std::uint32_t Mask(IntegerType type) {
    switch (type) {
    case IntegerType::I8:
    case IntegerType::U8:  return 255;
    case IntegerType::I16:
    case IntegerType::U16: return 65535;
    default:               (void)SignMask(type); return UINT32_MAX;
    }
}

/**
 * @brief Keep both halves in the same lexical scope without adding backend types.
 * @param value Validated and normalized word definitions or matching locals.
 * @return A typed integer handle. Plain u32 retains its native representation.
 * @throws std::logic_error For an inaccessible definition.
 */
Value Pack(const Parts& value) {
    if (value.type_ == IntegerType::U32) {
        return value.low_;
    }

    /*
     * The later word dominates subsequent valid uses of both halves.
     */
    const auto owner =
        Wide(value.type_) && value.high_.index_ > value.low_.index_ ? value.high_ : value.low_;
    return Detail::Recording::Current().Keep(value, owner);
}

/**
 * @brief Validate both words, including the distinction between a local and a snapshot.
 * @param value Candidate integer handle.
 * @param local Require mutable storage instead of a value.
 * @return A copy of the recorded word handles.
 * @throws std::logic_error For an expired, noninteger or mismatched operand.
 */
Parts Read(Value value, bool local = false) {
    auto&      graph = Detail::Recording::Current();
    const auto parts =
        graph.IsObject(value) ? graph.Recall<Parts>(value) : Parts{IntegerType::U32, value};
    const auto required = local ? "local<u32>" : "u32";
    if (graph.Resolve(parts.low_).type_ != required ||
        (Wide(parts.type_) && graph.Resolve(parts.high_).type_ != required)) {
        throw std::logic_error("Expected integer storage or snapshot");
    }
    return parts;
}

/**
 * @brief Disallow implicit coercions in integer expressions.
 * @param type Required representation.
 * @param value Candidate snapshot.
 * @return Validated operand.
 * @throws std::logic_error For a type or scope mismatch.
 */
Parts Match(IntegerType type, Value value) {
    const auto operand = Read(value);
    if (operand.type_ != type) {
        throw std::logic_error("Mismatched integer widths or signs");
    }
    return operand;
}

/**
 * @brief Materialize one bool as the carry bit of a word operation.
 * @param predicate A graph comparison.
 * @return Unsigned zero or one.
 * @throws std::logic_error For a non-boolean input.
 */
Value Flag(Value predicate) {
    return Select(predicate, UInt(1), UInt(0));
}

/**
 * @brief Order by biased high words and break ties using unsigned low words.
 * @param a Left integer.
 * @param b Right integer with the same representation.
 * @return A strict less-than predicate.
 * @throws std::logic_error For an inaccessible operand.
 */
Value Less(const Parts& a, const Parts& b) {
    const auto sign = SignMask(a.type_);
    const auto bias = [=](Value word) { return sign ? word ^ UInt(sign) : word; };
    if (!Wide(a.type_)) {
        return bias(a.low_) < bias(b.low_);
    }
    const auto tied = (a.high_ ^ b.high_) < UInt(1);
    return UInt(0) < Select(tied, Flag(a.low_ < b.low_), Flag(bias(a.high_) < bias(b.high_)));
}

/**
 * @brief Recover the upper half of an unsigned 32-by-32 product without wider instructions.
 * @param a First factor.
 * @param b Second factor.
 * @return High word including the carry from both cross products.
 * @throws std::logic_error For invalid operands.
 */
Value MultiplyHigh(Value a, Value b) {
    /*
     * Add the two middle terms separately so even 0xffffffff squared fits.
     */
    const auto mask = UInt(65535), shift = UInt(16);
    const auto al = a & mask, ah = a >> shift, bl = b & mask, bh = b >> shift;
    const auto middle = ah * bl + ((al * bl) >> shift);
    const auto carry  = (al * bh + (middle & mask)) >> shift;
    return ah * bh + (middle >> shift) + carry;
}

/**
 * @brief Shift words without ever passing the word width to a native shift.
 * @param a Source bits.
 * @param count Low word of the count, reduced modulo the integer width.
 * @param right Choose arithmetic or logical right shift according to the type.
 * @return Shifted value of the source type.
 * @throws std::logic_error For invalid operands.
 */
Value Shift(const Parts& a, Value count, bool right) {
    const auto type    = a.type_;
    const auto sign    = SignMask(type);
    const auto mask    = Mask(type);
    const auto amount  = count & UInt(mask == 255 ? 7 : mask == 65535 ? 15 : 31);
    const auto top     = Wide(type) ? a.high_ : a.low_;
    const auto fill    = right && sign ? Select(UInt(sign) <= top, UInt(mask), UInt(0)) : UInt(0);
    const auto shifted = right ? (((top ^ fill) >> amount) ^ fill) : a.low_ << amount;
    if (!Wide(type)) {
        return Integer(type, shifted);
    }

    /*
     * At counts 0 and 32 no bits cross the boundary within a word.
     */
    const auto small   = (count & UInt(32)) < UInt(1);
    const auto inverse = (UInt(0) - amount) & UInt(31);
    const auto cross   = right ? a.high_ << inverse : a.low_ >> inverse;
    const auto carry   = Select(amount < UInt(1), UInt(0), cross);
    if (right) {
        return Integer(
            type, Select(small, (a.low_ >> amount) | carry, shifted), Select(small, shifted, fill));
    }
    return Integer(
        type, Select(small, shifted, UInt(0)), Select(small, (a.high_ << amount) | carry, shifted));
}

/**
 * @brief Convert a magnitude with just one rounding to binary32.
 * @param magnitude Unsigned bits after taking the absolute value.
 * @return Floating node, including the magnitude of the signed minimum.
 * @throws std::logic_error For invalid operands.
 */
Value Floating(const Parts& magnitude) {
    if (!Wide(magnitude.type_)) {
        return Float(magnitude.low_);
    }

    /*
     * Find the bit length of the high word in five comparisons. Retain
     * 32 significant bits and fold all discarded bits into the last one.
     * The sticky bit distinguishes an exact tie from a value just above it.
     */
    const auto low = magnitude.low_, high = magnitude.high_;
    auto       prefix = high;
    auto       shift  = Flag(UInt(0) < high);
    for (unsigned stride = 16; stride; stride /= 2) {
        const auto part = prefix >> UInt(stride);
        const auto used = UInt(0) < part;
        prefix          = Select(used, part, prefix);
        shift           = shift + Select(used, UInt(stride), UInt(0));
    }

    /*
     * Both boundary shifts are represented by native zero-bit shifts.
     * At width 32 all of low contributes only to the sticky bit.
     */
    const auto inverse = (UInt(0) - shift) & UInt(31);
    const auto carry   = Select(shift < UInt(32), low >> (shift & UInt(31)), UInt(0));
    const auto sticky  = Flag(UInt(0) < (low << inverse));
    const auto kept    = Select(shift < UInt(1), low, (high << inverse) | carry | sticky);
    const auto scale   = AsFloat((shift + UInt(127)) << UInt(23));
    return Float(kept) * scale;
}

/**
 * @brief Use a restoring divide loop entirely inside the kernel.
 * @param x Unsigned dividend as two words.
 * @param y Unsigned divisor as two words.
 * @return Quotient and remainder. Both are zero for a zero divisor.
 * @throws std::logic_error For invalid inputs or recording scope.
 */
std::pair<Value, Value> DivideWide(const Parts& x, const Parts& y) {
    /*
     * The remainder is a prefix of a 64-bit dividend and cannot overflow.
     * Shift consumed bits out of the quotient before replacing them.
     */
    const auto zero = UInt(0), one = UInt(1), last = UInt(31);
    const auto ql = Local(x.low_), qh = Local(x.high_);
    const auto rl = Local(zero), rh = Local(zero);
    ForRange(UInt(64), [&](Value) {
        const auto low = ql.Get(), high = qh.Get();
        const auto prefix = rl.Get();
        const auto a      = (prefix << one) | (high >> last);
        const auto b      = (rh.Get() << one) | (prefix >> last);
        const auto keep   = Less({IntegerType::U64, a, b}, y);
        const auto borrow = Flag(a < y.low_);
        rl.Set(Select(keep, a, a - y.low_));
        rh.Set(Select(keep, b, b - y.high_ - borrow));
        ql.Set((low << one) | Select(keep, zero, one));
        qh.Set((high << one) | (low >> last));
    });
    const auto valid  = zero < (y.low_ | y.high_);
    const auto result = [&](Value lo, Value hi) {
        return Integer(x.type_, Select(valid, lo.Get(), zero), Select(valid, hi.Get(), zero));
    };
    return {result(ql, qh), result(rl, rh)};
}

/**
 * @brief Apply the required signs to the unsigned quotient and remainder.
 * @param a Dividend.
 * @param b Divisor of the same type.
 * @param remainder Request the C++ remainder.
 * @param floor Round a nonintegral quotient toward negative infinity.
 * @return Typed quotient or remainder with the native zero-divisor guard.
 * @throws std::logic_error For invalid operands.
 */
Value Divide(Value a, Value b, bool remainder, bool floor) {
    const auto type = Read(a).type_;
    (void)Match(type, b);
    const auto sign = SignMask(type);
    const auto x    = Read(sign ? Abs(a) : a);
    const auto y    = Read(sign ? Abs(b) : b);
    Value      q{}, r{};
    if (Wide(type)) {
        const auto pair = DivideWide(x, y);
        q               = pair.first;
        r               = pair.second;
    } else {
        if (!remainder) {
            q = Integer(type, x.low_ / y.low_);
        }
        if (remainder || (floor && sign)) {
            r = Integer(type, x.low_ % y.low_);
        }
    }
    if (!sign) {
        return remainder ? r : q;
    }

    /*
     * Truncation follows the sign of the quotient, remainder that of the dividend.
     * Floor additionally decrements a negative quotient if division was inexact.
     */
    const auto zero = Integer(type, 0);
    if (remainder) {
        return Select(a < zero, -r, r);
    }
    const auto negative   = UInt(0) < (Flag(a < zero) ^ Flag(b < zero));
    const auto correction = floor ? Select(Detail::IntegerTruth(r), Integer(type, 1), zero) : zero;
    return Select(negative, floor ? -q - correction : -q, q);
}
}  // namespace

/**
 * @brief Record a fixed-width scalar from a low u32 word, zero-extending to 64 bits.
 * @param type Requested width and sign.
 * @param low Raw unsigned word.
 * @return Integer snapshot with any excess bits discarded.
 * @throws std::logic_error For invalid scope, representation or word type.
 */
Value Integer(IntegerType type, Value low) {
    const auto mask = Mask(type);
    (void)Match(IntegerType::U32, low);
    if (Wide(type)) {
        return Pack({type, low, UInt(0)});
    }
    return Pack({type, mask == UINT32_MAX ? low : low & UInt(mask)});
}

/**
 * @brief Record a 64-bit scalar from two u32 words without host conversion.
 * @param type I64 or U64.
 * @param low Least significant word.
 * @param high Most significant word.
 * @return Integer snapshot in the current recording.
 * @throws std::logic_error For invalid scope, representation or word types.
 */
Value Integer(IntegerType type, Value low, Value high) {
    if (!Wide(type)) {
        throw std::invalid_argument("Two words require a 64-bit integer");
    }
    (void)Match(IntegerType::U32, low);
    (void)Match(IntegerType::U32, high);
    return Pack({type, low, high});
}

/**
 * @brief Record an integer literal, retaining exactly its low width bits.
 * @param type Requested width and sign.
 * @param bits Literal bits, including negative constants converted modulo 2^64.
 * @return Typed immutable scalar.
 * @throws std::logic_error For invalid scope or representation.
 */
Value Integer(IntegerType type, std::uint64_t bits) {
    const auto low = UInt(static_cast<std::uint32_t>(bits) & Mask(type));
    return Pack({type, low, Wide(type) ? UInt(static_cast<std::uint32_t>(bits >> 32)) : Value{}});
}

/**
 * @brief Read the low bits of a snapshot without sign extension.
 * @param value Integer expression.
 * @return Native u32 node, zero-padded for 8-bit and 16-bit inputs.
 * @throws std::logic_error For a noninteger, local or inaccessible value.
 */
Value LowWord(Value value) {
    return Read(value).low_;
}

/**
 * @brief Read the most significant word of a 64-bit snapshot.
 * @param value I64 or U64 expression.
 * @return Native u32 node retaining the sign bit.
 * @throws std::logic_error For an invalid snapshot or a smaller width.
 */
Value HighWord(Value value) {
    const auto a = Read(value);
    if (!Wide(a.type_)) {
        throw std::logic_error("Expected a 64-bit integer");
    }
    return a.high_;
}

/**
 * @brief Invert each bit within the operand width.
 * @param value Integer scalar, vector or matrix.
 * @return Bitwise complement with the original shape and integer type.
 * @throws std::logic_error For an invalid snapshot.
 */
Value operator~(Value value) {
    if (Detail::IsLinear(value)) {
        /*
         * Keep the original dimensions, including a single-column matrix.
         * IntegerLike rejects floating aggregates before any expansion.
         */
        const auto shape    = Detail::ReadLinear(value);
        auto       elements = shape->elements_;
        const auto mask     = Detail::IntegerLike(elements.front(), UINT64_MAX);
        for (auto& element : elements) {
            element = element ^ mask;
        }
        return Detail::PackLinear(shape->rows_, shape->columns_, std::move(elements));
    }
    return value ^ Integer(Read(value).type_, UINT64_MAX);
}

/**
 * @brief Divide two integers rounding the quotient toward negative infinity.
 * @param a Dividend.
 * @param b Divisor of the same type.
 * @return Integer quotient or zero for a zero divisor.
 * @throws std::logic_error For invalid or mismatched operands.
 */
Value FloorDiv(Value a, Value b) {
    return Divide(a, b, false, true);
}

namespace Detail {

/**
 * @brief Check for a recording-time type tag, leaving native u32 on its fast path.
 * @param value Candidate object.
 * @return True for a typed integer local or snapshot.
 * @throws std::logic_error Outside a recording.
 */
bool IsTaggedInteger(Value value) {
    return Recording::Current().Holds<Parts>(value);
}

/**
 * @brief Recognize both native and tagged integer values.
 * @param value Candidate scalar.
 * @return True for an integer.
 * @throws std::logic_error For a stale handle.
 */
bool IsInteger(Value value) {
    auto& graph = Recording::Current();
    return graph.IsObject(value) ? IsTaggedInteger(value) : graph.Resolve(value).type_ == "u32";
}

/**
 * @brief Inspect a validated integer without discarding its width or sign.
 * @param value Integer snapshot from the active recording.
 * @return Declared type, including native U32.
 * @throws std::logic_error For an invalid snapshot.
 */
IntegerType IntegerTypeOf(Value value) {
    return Read(value).type_;
}

/**
 * @brief Test a snapshot for any nonzero bit.
 * @param value Integer expression.
 * @return Boolean predicate, including the high word at width 64.
 * @throws std::logic_error For invalid arguments.
 */
Value IntegerTruth(Value value) {
    const auto a = Read(value);
    return UInt(0) < (Wide(a.type_) ? a.low_ | a.high_ : a.low_);
}

/**
 * @brief Build a constant with the same representation as a snapshot.
 * @param value Integer expression.
 * @param bits Low literal bits.
 * @return Typed integer literal.
 * @throws std::logic_error For invalid scope or type.
 */
Value IntegerLike(Value value, std::uint64_t bits) {
    return Integer(Read(value).type_, bits);
}

/**
 * @brief Count set bits without sign extension at narrow widths.
 * @param value Integer expression.
 * @return Native unsigned count.
 * @throws std::logic_error For invalid scope or type.
 */
Value IntegerCount(Value value) {
    const auto a   = Read(value);
    const auto low = BitCount(a.low_);
    return Wide(a.type_) ? low + BitCount(a.high_) : low;
}

/**
 * @brief Lower fixed-arity integer operations through validated u32 nodes.
 * @param op Operation selected by a typed factory.
 * @param args Operands in graph order.
 * @return Typed handle, native predicate or an empty handle after assignment.
 * @throws std::logic_error For unsupported operations or incompatible operands.
 */
Value IntegerOp(Op op, std::initializer_list<Value> args) {
    const auto v    = args.begin();
    const auto x    = v[op == Op::SELECT ? 1 : 0];
    const auto a    = Read(x, op == Op::GET || op == Op::SET);
    const auto type = a.type_;
    const bool wide = Wide(type);
    const auto low = a.low_, high = a.high_;
    switch (op) {
    case Op::LOCAL: return Pack({type, Local(low), wide ? Local(high) : Value{}});
    case Op::GET:   return Pack({type, low.Get(), wide ? high.Get() : Value{}});
    case Op::SET:   {
        const auto b = Match(type, v[1]);
        low.Set(b.low_);
        if (wide) {
            high.Set(b.high_);
        }
        return {};
    }
    case Op::SELECT: {
        /*
         * Validate the predicate before splitting the arms. A tagged
         * integer condition would otherwise reenter this same expansion.
         */
        if (Recording::Current().Resolve(v[0]).type_ != "bool") {
            throw std::logic_error("Expected a boolean integer selection predicate");
        }
        const auto b = Match(type, v[2]);
        return Pack(
            {type, Select(v[0], low, b.low_), wide ? Select(v[0], high, b.high_) : Value{}});
    }
    case Op::CAST: {
        if (!SignMask(type)) {
            return Floating(a);
        }
        const auto result = Floating(Read(Abs(x)));
        return Select(x < Integer(type, 0), -result, result);
    }
    case Op::NEG: return Integer(type, 0) - x;
    case Op::ABS: return SignMask(type) ? Select(x < Integer(type, 0), -x, x) : x;
    case Op::DIV:
    case Op::REM: return Divide(x, v[1], op == Op::REM, false);
    default:      break;
    }

    /*
     * Reject unknown unary operations before reading a second argument.
     */
    if (args.size() != 2) {
        throw std::logic_error("Unsupported integer operation");
    }
    const auto y = v[1];
    const auto b = Match(type, y);
    switch (op) {
    case Op::LT:  return Less(a, b);
    case Op::LE:  return Flag(Less(b, a)) < UInt(1);
    case Op::MIN: return Select(Less(a, b), x, y);
    case Op::MAX: return Select(Less(b, a), x, y);
    case Op::SHL:
    case Op::SHR: return Shift(a, b.low_, op == Op::SHR);
    case Op::BIT_AND:
    case Op::BIT_OR:
    case Op::BIT_XOR:
        return Pack({type, Emit(op, {low, b.low_}), wide ? Emit(op, {high, b.high_}) : Value{}});
    case Op::ADD:
    case Op::SUB:
    case Op::MUL: break;
    default:      throw std::logic_error("Unsupported integer operation");
    }

    /*
     * Unsigned wraparound preserves the low bits for both signs.
     * Only the upper word needs the carry, borrow or partial products.
     */
    const auto result = Emit(op, {low, b.low_});
    if (!wide) {
        return Integer(type, result);
    }
    if (op == Op::ADD) {
        return Pack({type, result, high + b.high_ + Flag(result < low)});
    }
    if (op == Op::SUB) {
        return Pack({type, result, high - b.high_ - Flag(low < b.low_)});
    }
    return Pack({type, result, MultiplyHigh(low, b.low_) + high * b.low_ + low * b.high_});
}

}  // namespace Detail
}  // namespace XOS::Parallix
