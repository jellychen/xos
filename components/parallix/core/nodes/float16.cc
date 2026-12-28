/**
 * @file float16.cc
 * @brief Record binary16 and bfloat16 arithmetic using portable binary32 and unsigned nodes.
 */

#include "float16.h"

#include "float64-access.h"

#include "float16-access.h"
#include "scalar.h"
#include "../ir/recording.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief Retain the interpretation of one zero-extended word during recording.
 */
struct Encoded {
    /**
     * @brief Unsigned definition or mutable storage in the same lexical scope.
     */
    Value bits_;

    /**
     * @brief Select eight exponent bits for bfloat16 or five for binary16.
     */
    bool bfloat_;
};

/**
 * @brief Bind a normalized payload or local to its recording scope.
 * @param bits Unsigned word containing only the low sixteen bits.
 * @param bfloat Select bfloat16 encoding.
 * @return Typed graph handle.
 * @throws std::logic_error For an inaccessible definition.
 */
Value Pack(Value bits, bool bfloat) {
    return Detail::Recording::Current().Keep(Encoded{bits, bfloat}, bits);
}

/**
 * @brief Check payload lifetime and distinguish a snapshot from mutable storage.
 * @param value Typed graph operand.
 * @param local Require a local handle.
 * @return Validated encoding and payload.
 * @throws std::logic_error For an expired or incompatible operand.
 */
Encoded Read(Value value, bool local = false) {
    auto&      graph  = Detail::Recording::Current();
    const auto result = graph.Recall<Encoded>(value);
    if (graph.Resolve(result.bits_).type_ != (local ? "local<u32>" : "u32")) {
        throw std::logic_error("Expected a 16-bit floating local or snapshot");
    }
    return result;
}

/**
 * @brief Require matching operand formats before emitting any arithmetic.
 * @param a Validated first operand.
 * @param other Second operand.
 * @return Unsigned payload of the second operand.
 * @throws std::logic_error For a type or scope mismatch.
 */
Value Match(Encoded a, Value other) {
    const auto b = Read(other);
    if (a.bfloat_ != b.bfloat_) {
        throw std::logic_error("Cannot mix binary16 and bfloat16");
    }
    return b.bits_;
}

/**
 * @brief Split binary32 into a sign, rounded significand and biased exponent.
 * @param bits Binary32 encoding.
 * @return Low sixteen bits with nearest-even rounding and preserved NaN payload.
 * @throws std::logic_error For an invalid operand or scope.
 */
Value RoundHalf(Value bits) {
    /*
     * Adding half an ulp minus one and the retained low bit implements
     * ties to even. A carry at 65520 produces infinity automatically.
     */
    const auto sign   = (bits >> UInt(16)) & UInt(0x8000);
    const auto body   = bits & UInt(0x7fffffffu);
    const auto top    = body >> UInt(13);
    const auto normal = ((body + UInt(4095) + (top & UInt(1))) >> UInt(13)) - UInt(0x1c000);
    const auto special =
        Select(UInt(0x7f800000) < body, UInt(0x7e00) | (top & UInt(1023)), UInt(0x7c00));

    /*
     * Subnormals have a fixed quantum of 2^-24. Shift the implicit
     * leading one too. Mask both dynamic shifts since selects are eager.
     */
    const auto mantissa  = (body & UInt(0x7fffff)) | UInt(0x800000);
    const auto shift     = (UInt(126) - (body >> UInt(23))) & UInt(31);
    const auto half      = UInt(1) << ((shift - UInt(1)) & UInt(31));
    const auto odd       = (mantissa >> shift) & UInt(1);
    const auto small     = (mantissa + (half - UInt(1)) + odd) >> shift;
    const auto subnormal = Select(body < UInt(0x33000000), UInt(0), small);
    return sign | Select(
                      body < UInt(0x38800000),
                      subnormal,
                      Select(body < UInt(0x47800000), normal, special));
}

/**
 * @brief Round binary32 to bfloat16 with the Warp CPU NaN rule.
 * @param bits Binary32 encoding.
 * @return Zero-extended bfloat16 payload.
 * @throws std::logic_error For an invalid operand or scope.
 */
Value RoundBFloat(Value bits) {
    /*
     * A NaN whose entire payload is discarded must remain a NaN.
     * Retain signaling payloads and both infinities in every other case.
     */
    const auto top     = bits >> UInt(16);
    const auto rounded = (bits + UInt(32767) + (top & UInt(1))) >> UInt(16);
    const auto body    = bits & UInt(0x7fffffffu);
    const auto payload = Select(body < UInt(0x7f800001), top, top | UInt(64));
    const auto special = Select((top & UInt(127)) < UInt(1), payload, top);
    return Select(body < UInt(0x7f800000), rounded, special);
}

/**
 * @brief Convert a checked encoding to a scalar expression.
 * @param a Typed snapshot.
 * @return Corresponding binary32 value.
 * @throws std::logic_error For a stale operand.
 */
Value Expand(Encoded a) {
    return a.bfloat_ ? AsFloat(a.bits_ << UInt(16)) : Detail::ExpandHalf(a.bits_, true);
}

/**
 * @brief Round a scalar as part of another logical operation.
 * @param value Expanded binary32 result.
 * @param bfloat Select the eight-bit exponent encoding.
 * @return Typed result without a separate conversion in the derivative tape.
 * @throws std::logic_error For an invalid input type or scope.
 */
Value RoundTo(Value value, bool bfloat) {
    const auto word = AsUInt(value);
    return Pack(bfloat ? RoundBFloat(word) : RoundHalf(word), bfloat);
}
}  // namespace

/**
 * @brief Round a binary32 expression to binary16.
 * @param value Binary32 snapshot.
 * @return Typed binary16 expression.
 * @throws std::logic_error For a non-binary32 or stale operand.
 */
Value Float16(Value value) {
    return Detail::Recording::Current().TrackFloat16(Op::CAST, {value}, RoundTo(value, false));
}

/**
 * @brief Round a binary32 expression to bfloat16.
 * @param value Binary32 snapshot.
 * @return Typed bfloat16 expression.
 * @throws std::logic_error For a non-binary32 or stale operand.
 */
Value BFloat16(Value value) {
    return Detail::Recording::Current().TrackFloat16(Op::CAST, {value}, RoundTo(value, true));
}

/**
 * @brief Record a binary16 literal.
 * @param value Binary32 literal.
 * @return Rounded binary16 expression.
 * @throws std::logic_error Outside a recording.
 */
Value Float16(float value) {
    return Float16(Constant(value));
}

/**
 * @brief Record a bfloat16 literal.
 * @param value Binary32 literal.
 * @return Rounded bfloat16 expression.
 * @throws std::logic_error Outside a recording.
 */
Value BFloat16(float value) {
    return BFloat16(Constant(value));
}

/**
 * @brief Interpret the low sixteen bits as binary16 without rounding.
 * @param bits Unsigned word.
 * @return Typed binary16 expression with the original payload.
 * @throws std::logic_error For a non-u32 or stale operand.
 */
Value AsFloat16(Value bits) {
    return Pack(bits & UInt(65535), false);
}

/**
 * @brief Interpret the low sixteen bits as bfloat16 without rounding.
 * @param bits Unsigned word.
 * @return Typed bfloat16 expression with the original payload.
 * @throws std::logic_error For a non-u32 or stale operand.
 */
Value AsBFloat16(Value bits) {
    return Pack(bits & UInt(65535), true);
}

/**
 * @brief Extract a binary16 or bfloat16 encoding without numerical conversion.
 * @param value Typed floating snapshot.
 * @return Zero-extended unsigned word.
 * @throws std::logic_error For a mismatched or expired operand.
 */
Value Bits16(Value value) {
    return Read(value).bits_;
}

namespace Detail {

/**
 * @brief Decode a half payload for a numeric conversion or a texture read.
 * @param bits Zero-extended half encoding.
 * @param quiet Quiet signaling NaNs on numeric conversion.
 * @return Exact binary32 expression with the original sign.
 * @throws std::logic_error For an invalid word or scope.
 */
Value ExpandHalf(Value bits, bool quiet) {
    const auto sign      = (bits & UInt(0x8000)) << UInt(16);
    const auto body      = bits & UInt(0x7fff);
    const auto shifted   = body << UInt(13);
    const auto subnormal = AsUInt(Float(body) * 0x1p-24f);
    const auto normal    = shifted + UInt(0x38000000);
    auto       special   = shifted | UInt(0x7f800000);
    if (quiet) {
        special = special | Select(UInt(0x7c00) < body, UInt(0x400000), UInt(0));
    }
    return AsFloat(
        sign | Select(body < UInt(1024), subnormal, Select(body < UInt(0x7c00), normal, special)));
}

/**
 * @brief Detect either narrow floating format during graph construction.
 * @param value Candidate handle.
 * @return True for a binary16 or bfloat16 snapshot or local.
 * @throws std::logic_error Outside a recording.
 */
bool IsFloat16(Value value) {
    return Recording::Current().Holds<Encoded>(value);
}

/**
 * @brief Restrict shaped low-precision algebra to binary16.
 * @param value Candidate narrow snapshot.
 * @return True for the five-bit exponent format.
 * @throws std::logic_error For an expired handle or local.
 */
bool IsBinary16(Value value) {
    return IsFloat16(value) && !Read(value).bfloat_;
}

/**
 * @brief Round a binary32 result to the format of a narrow operand.
 * @param model Binary16 or bfloat16 snapshot.
 * @param result Binary32 expression.
 * @return Newly rounded typed snapshot.
 * @throws std::logic_error For incompatible operands or scope.
 */
Value NarrowLike(Value model, Value result) {
    return Read(model).bfloat_ ? BFloat16(result) : Float16(result);
}

/**
 * @brief Construct a scalar constant with the same precision as the operand.
 * @param model Scalar or aggregate scalar coefficient.
 * @param literal Binary32 constant.
 * @return Rounded literal or the original binary32 constant.
 * @throws std::logic_error For invalid recording scope.
 */
Value FloatLike(Value model, float literal) {
    if (IsFloat64(model)) {
        return Float64(literal);
    }
    /*
     * Zero and one dominate seed and accumulator construction. Pack their
     * exact words directly, keeping the sign of a negative zero intact.
     */
    if (IsFloat16(model) && (literal == 0.0f || literal == 1.0f)) {
        const auto bfloat = Read(model).bfloat_;
        const auto bits =
            literal == 1.0f ? (bfloat ? 0x3f80u : 0x3c00u) : (std::signbit(literal) ? 0x8000u : 0u);
        return Pack(UInt(bits), bfloat);
    }
    const auto value = Constant(literal);
    return IsFloat16(model) ? NarrowLike(model, value) : value;
}

/**
 * @brief Require two snapshots with identical narrow floating formats.
 * @param a First floating expression.
 * @param b Second floating expression.
 * @throws std::logic_error For mismatched precision or scope.
 */
void CheckFloat16(Value a, Value b) {
    (void)Match(Read(a), b);
}

/**
 * @brief Create a fresh packed component for a consecutive derivative group.
 * @param value Binary16 component with an earlier storage instruction.
 * @param mask Shared word retaining the low sixteen bits.
 * @return Binary16 handle whose storage follows the previous component immediately.
 * @throws std::logic_error For an incompatible component or scope.
 */
Value CopyHalf(Value value, Value mask) {
    if (!IsBinary16(value)) {
        throw std::logic_error("Expected a binary16 group component");
    }
    return Pack(Bits16(value) & mask, false);
}

namespace {
/**
 * @brief Expand a narrow floating operation at the original rounding boundary.
 * @param op Primitive graph operation.
 * @param args Arguments in graph order.
 * @return A typed result, native predicate, widened scalar or empty assignment result.
 * @throws std::logic_error For incompatible or unsupported operands.
 */
Value Lower(Op op, std::initializer_list<Value> args) {
    const auto v    = args.begin();
    const auto x    = v[op == Op::SELECT ? 1 : 0];
    const auto a    = Read(x, op == Op::GET || op == Op::SET);
    const auto bits = a.bits_;
    switch (op) {
    case Op::LOCAL: return Pack(Local(bits), a.bfloat_);
    case Op::GET:   return Pack(bits.Get(), a.bfloat_);
    case Op::SET:   bits.Set(Match(a, v[1])); return {};
    case Op::SELECT:
        if (Recording::Current().Resolve(v[0]).type_ != "bool") {
            throw std::logic_error("Expected a boolean floating selection predicate");
        }
        return Pack(Select(v[0], bits, Match(a, v[2])), a.bfloat_);
    case Op::CAST: return Expand(a);
    case Op::ABS:  return Pack(bits & UInt(0x7fff), a.bfloat_);
    case Op::NEG:  {
        /*
         * Subtraction from positive zero quiets NaNs without changing
         * their signs and maps both zeros to positive zero. Flip finite
         * nonzero signs in integer storage so GPUs retain subnormals.
         */
        const auto body    = bits & UInt(0x7fff);
        const auto nan     = UInt(a.bfloat_ ? 0x7f80 : 0x7c00) < body;
        const auto quiet   = bits | UInt(a.bfloat_ ? 64 : 512);
        const auto negated = Select(body < UInt(1), UInt(0), bits ^ UInt(0x8000));
        return Pack(Select(nan, quiet, negated), a.bfloat_);
    }
    case Op::ACOS:
    case Op::ASIN:    return RoundTo(Emit(op, {Min(Max(Expand(a), -1.0f), 1.0f)}), a.bfloat_);
    case Op::SQRT:
    case Op::SIN:
    case Op::COS:
    case Op::TRUNC:
    case Op::FLOOR:
    case Op::CEIL:
    case Op::TAN:
    case Op::ATAN:
    case Op::SINH:
    case Op::COSH:
    case Op::TANH:
    case Op::CBRT:
    case Op::ERF:
    case Op::ERFC:
    case Op::ERFINV:
    case Op::ERFCINV:
    case Op::EXP:
    case Op::LOG:
    case Op::LOG2:    return RoundTo(Emit(op, {Expand(a)}), a.bfloat_);
    case Op::MUL:     {
        /*
         * Structural zeros in diagonal matrices need neither two expansions
         * nor rounding. A shader may fold zero times infinity to zero.
         * Handle signed zero, invalid products and NaN payloads in bits
         * while retaining the multiply in the derivative tape.
         */
        const auto b      = Match(a, v[1]);
        const auto isZero = [](Value x) {
            const auto& node = Recording::Current().Resolve(x);
            return node.op_ == Op::UINT && !(node.data_ & 0x7fff);
        };
        const bool first = isZero(bits);
        if (first || isZero(b)) {
            const auto other = first ? b : bits;
            const auto sign  = (bits ^ b) & UInt(0x8000);
            const auto body  = other & UInt(0x7fff);
            const auto inf   = UInt(a.bfloat_ ? 0x7f80 : 0x7c00);
            const auto quiet = UInt(a.bfloat_ ? 0x40 : 0x200);
            const auto nan   = Select(inf < body, other, inf) | quiet;
            return Pack(Select(body < inf, sign, nan), a.bfloat_);
        }
        return RoundTo(Emit(op, {Expand(a), Expand({b, a.bfloat_})}), a.bfloat_);
    }
    case Op::ADD:
    case Op::SUB:
    case Op::DIV:
    case Op::REM:
    case Op::MIN:
    case Op::MAX:
    case Op::POW:
    case Op::ATAN2: {
        const auto b = Match(a, v[1]);
        return RoundTo(Emit(op, {Expand(a), Expand({b, a.bfloat_})}), a.bfloat_);
    }
    case Op::LT:
    case Op::LE: {
        /*
         * Unsigned keys coincide for both zeros. Keep unordered
         * comparisons false even on hardware that flushes subnormals.
         */
        const auto b    = Match(a, v[1]);
        const auto sign = UInt(0x8000), mask = UInt(0x7fff);
        const auto key = [&](Value word) {
            return Select(word < sign, sign + word, sign - (word & mask));
        };
        const auto left = key(bits), right = key(b);
        const auto ordered = Max(bits & mask, b & mask) <= UInt(a.bfloat_ ? 0x7f80 : 0x7c00);
        const auto test    = op == Op::LT ? left < right : left <= right;
        return UInt(0) < Select(ordered, Select(test, UInt(1), UInt(0)), UInt(0));
    }
    default: throw std::logic_error("Unsupported 16-bit floating operation");
    }
}

}  // namespace

/**
 * @brief Expand a narrow floating operation at the original rounding boundary.
 * @param op Primitive graph operation.
 * @param args Arguments in graph order.
 * @return A typed result, native predicate, widened scalar or empty assignment result.
 * @throws std::logic_error For incompatible or unsupported operands.
 */
Value Float16Op(Op op, std::initializer_list<Value> args) {
    /*
     * Mutable reads require an explicit differentiation target. Predicates
     * are consumed by selections but carry no cotangent themselves.
     */
    const auto result = Lower(op, args);
    if (op == Op::LOCAL || op == Op::GET || op == Op::SET || op == Op::LT || op == Op::LE) {
        return result;
    }
    return Recording::Current().TrackFloat16(op, args, result);
}

}  // namespace Detail
}  // namespace XOS::Parallix
