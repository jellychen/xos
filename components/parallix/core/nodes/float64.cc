/**
 * @file float64.cc
 * @brief Record binary64 values as scoped word pairs with typed reverse-mode rules.
 */

#include "float64.h"

#include "atomic.h"
#include "float16-access.h"
#include "float64-access.h"
#include "../ir/float64-arithmetic.h"
#include "integer-access.h"
#include "scalar.h"
#include "../host-angle.h"
#include "../ir/recording.h"

#include <bit>
#include <numbers>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief Keep two SSA words together without exposing native device types.
 */
struct DoubleWords {
    /**
     * @brief Low fraction bits.
     */
    Value low_;

    /**
     * @brief Sign, exponent and high fraction bits.
     */
    Value high_;
};

/**
 * @brief Validate both halves at their point of use.
 * @param value Binary64 handle.
 * @param local Require a mutable pair instead of a snapshot.
 * @return Two checked word handles.
 * @throws std::logic_error For stale, mixed or mutable operands.
 */
DoubleWords Read(Value value, bool local = false) {
    auto&      graph = Detail::Recording::Current();
    const auto parts = graph.Recall<DoubleWords>(value);
    const auto type  = local ? "local<u32>" : "u32";
    if (graph.Resolve(parts.low_).type_ != type || graph.Resolve(parts.high_).type_ != type) {
        throw std::logic_error("Expected a binary64 word pair");
    }
    return parts;
}

/**
 * @brief Construct an unsigned word-pair literal.
 * @param value Bit pattern to record.
 * @return Unsigned integer node.
 * @throws std::logic_error Outside a recording.
 */
Value Bits(std::uint64_t value) {
    return Integer(IntegerType::U64, value);
}

/**
 * @brief Interpret both words of a scoped snapshot as an unsigned integer.
 * @param value Binary64 operand.
 * @return Unsigned integer expression.
 * @throws std::logic_error For invalid operands.
 */
Value Raw(Value value) {
    const auto words = Read(value);
    return Integer(IntegerType::U64, words.low_, words.high_);
}

/**
 * @brief Anchor a floating result at a fresh instruction even when either word was reused.
 * @param bits Unsigned integer encoding.
 * @return Binary64 snapshot.
 * @throws std::logic_error For invalid operands.
 */
Value Pack(Value bits) {
    return AsFloat64(LowWord(bits), HighWord(bits));
}

/**
 * @brief Compare IEEE encodings with both zeros equal and NaNs unordered.
 * @param a Left word pair.
 * @param b Right word pair.
 * @param inclusive Include equal operands.
 * @return Ordered comparison predicate.
 * @throws std::logic_error For invalid operands.
 */
Value Compare(Value a, Value b, bool inclusive) {
    const auto zero = Bits(0), sign = Bits(1ull << 63);
    const auto limit = Bits(0x7ff0000000000000ull);
    const auto mask  = Bits(0x7fffffffffffffffull);
    const auto left = a & mask, right = b & mask;
    const auto key = [&](Value bits, Value magnitude) {
        return Select(bits < sign, sign + magnitude, sign - magnitude);
    };
    const auto x = key(a, left), y = key(b, right);
    const auto valid   = Max(left, right) <= limit;
    const auto ordered = inclusive ? x <= y : x < y;
    return UInt(0) < Select(valid, Select(ordered, UInt(1), UInt(0)), LowWord(zero));
}

/**
 * @brief Round a finite magnitude by clearing fraction bits and conditionally adding one unit.
 * @param value Binary64 snapshot.
 * @param op Floor, ceiling or truncation for directed rounding.
 * @param nearest Use nearest-integer rounding.
 * @param even Break nearest ties toward the even neighbor.
 * @return Rounded binary64 value including signed zero.
 * @throws std::logic_error For invalid operands.
 */
Value Integral(Value value, Op op, bool nearest, bool even) {
    const auto bits = Raw(value), one = Bits(1), zero = Bits(0);
    const auto magnitude = bits & Bits(0x7fffffffffffffffull), sign = bits ^ magnitude;
    const auto field    = HighWord(magnitude) >> UInt(20);
    const auto amount   = UInt(1075) - field;
    const auto unit     = one << Integer(IntegerType::U64, amount, UInt(0));
    const auto fraction = magnitude & (unit - one);
    const auto whole    = magnitude - fraction;
    const auto full = Bits(0x3ff0000000000000ull), half = Bits(0x3fe0000000000000ull);
    Value      normal = whole, small = zero;
    if (nearest) {
        const auto doubled = fraction + fraction;
        const auto parity  = Detail::IntegerTruth(whole & unit);
        const auto bias    = even ? Select(parity, one, zero) : one;
        normal             = whole + Select(unit < doubled + bias, unit, zero);
        small              = Select(even ? half < magnitude : half <= magnitude, full, zero);
    } else if (op != Op::TRUNC) {
        const auto away      = op == Op::FLOOR ? Detail::IntegerTruth(sign) : sign < one;
        const auto increment = [&](Value rest, Value delta) {
            return Select(away, Select(Detail::IntegerTruth(rest), delta, zero), zero);
        };
        normal = whole + increment(fraction, unit);
        small  = increment(magnitude, full);
    }
    const auto rounded = Select(field < UInt(1023), small, normal) | sign;
    const auto special =
        Select(Bits(0x7ff0000000000000ull) < magnitude, bits | Bits(0x8000000000000ull), bits);
    return Pack(Select(field < UInt(1075), rounded, special));
}

/**
 * @brief Retain arithmetic as a typed instruction until gradients and shapes are known.
 * @param op Binary64 operation with one through three operands.
 * @param args Immutable binary64 operand handles.
 * @param paired Use paired angle reduction for this sine or cosine.
 * @return Fresh pair of word projections owned by the current scope.
 * @throws std::logic_error For invalid arguments or scope.
 */
Value Arithmetic(Op op, std::initializer_list<Value> args, bool paired = false) {
    auto&                graph = Detail::Recording::Current();
    std::array<Value, 6> words{};
    if (args.size() == 0 || args.size() > 3) {
        throw std::logic_error("Invalid binary64 instruction arity");
    }
    unsigned next = 0;
    for (auto value : args) {
        const auto x  = Read(value);
        words[next++] = x.low_;
        words[next++] = x.high_;
    }
    const auto code = static_cast<std::size_t>(op) | (paired ? Detail::kPairedDoubleAngle : 0);
    const auto call = graph.Append(Op::CALL, "f64", std::span(words).first(next), code);
    const auto low  = graph.Append(Op::RESULT, "u32", std::array{call}, 0);
    const auto high = graph.Append(Op::RESULT, "u32", std::array{call}, 1);
    return graph.Keep(DoubleWords{low, high}, high);
}

/**
 * @brief Record the derivative of a binary64 elementary function as ordinary graph operations.
 * @param op Function whose forward value is available.
 * @param x Original input before domain clamping.
 * @param result Forward value for functions whose derivative uses the rounded output.
 * @param seed Incoming cotangent.
 * @return Binary64 contribution to the input adjoint.
 * @throws std::logic_error For unsupported functions or invalid expressions.
 */
Value UnarySlope(Op op, Value x, Value result, Value seed) {
    /*
     * Retain the order of reciprocals, scaling and seed multiplication.
     * Subtracting from zero preserves a propagated NaN's sign.
     */
    const auto zero = Float64(0), one = Float64(1);
    switch (op) {
    case Op::SIN:  return Cos(x) * seed;
    case Op::COS:  return zero - Sin(x) * seed;
    case Op::SINH: return Cosh(x) * seed;
    case Op::COSH: return Sinh(x) * seed;
    case Op::TANH: return (one - result * result) * seed;
    case Op::ATAN: return seed / (x * x + one);
    case Op::ASIN:
    case Op::ACOS: {
        /*
         * Only the primal is clamped. Skip a zero, negative or unordered
         * radicand without evaluating a singular reciprocal on that lane.
         */
        const auto r     = one - x * x;
        const auto valid = zero < r;
        const auto slope = (one / Sqrt(Select(valid, r, one))) * seed;
        return Select(valid, op == Op::ACOS ? zero - slope : slope, zero);
    }
    case Op::TAN: {
        /*
         * The original guard excludes either zero, but not NaNs.
         */
        const auto c    = Cos(x);
        const auto skip = Abs(c) <= zero;
        return Select(skip, zero, (one / Select(skip, one, c * c)) * seed);
    }
    case Op::CBRT:    return Float64(1.0 / 3.0) * (one / (result * result)) * seed;
    case Op::EXP:     return result * seed;
    case Op::LOG:     return (one / x) * seed;
    case Op::LOG2:    return (one / x) * Float64(1.0 / std::numbers::ln2) * seed;
    case Op::LOG10:   return (one / x) * Float64(1.0 / std::numbers::ln10) * seed;
    case Op::ERF:
    case Op::ERFC:
    case Op::ERFINV:
    case Op::ERFCINV: {
        /*
         * Inverse functions use the positive exponent of the exact
         * forward result. A reciprocal of the density rounds differently.
         * Flip the sign of the square to keep the original negated NaN
         * even when the compiler commutes the multiplication operands.
         */
        const bool inverse = op == Op::ERFINV || op == Op::ERFCINV;
        const auto factor =
            inverse ? Float64(0.88622692545275801365) * Exp(result * result)
                    : Float64(2.0 * std::numbers::inv_sqrtpi) * Exp(Detail::NativeNegate(x * x));
        const auto slope = factor * seed;
        return op == Op::ERFC || op == Op::ERFCINV ? zero - slope : slope;
    }
    default: throw std::logic_error("Unknown binary64 derivative");
    }
}

/**
 * @brief Preserve a typed elementary call until host backend selection.
 * @param op Function with one or two binary64 arguments.
 * @param args Inputs in Warp order, including vertical coordinate first for atan2.
 * @return A scoped result carrying its analytic reverse rule.
 * @throws std::logic_error For wrong arity, mixed types or a portable program.
 */
Value Elementary(Op op, std::initializer_list<Value> args) {
    auto&      graph  = Detail::Recording::Current();
    const bool binary = op == Op::ATAN2 || op == Op::POW;
    if (graph.Program().Math() != MathMode::WARP_CPU) {
        throw std::invalid_argument("Binary64 elementary functions require MathMode::WARP_CPU");
    }
    if (args.size() != (binary ? 2u : 1u)) {
        throw std::invalid_argument("Invalid binary64 function arity");
    }

    /*
     * Materialize the primal once. Register graph operations rather than
     * a host-only derivative callback so higher derivatives remain valid.
     */
    const auto x = *args.begin(), result = Arithmetic(op, args);
    if (!binary) {
        return graph.WithPullback(
            x, result, [=](Value seed) { return UnarySlope(op, x, result, seed); });
    }
    const auto y = args.begin()[1];
    return graph.WithPullbacks(std::array{x, y}, result, [=](Value seed) -> std::vector<Value> {
        if (op == Op::POW) {
            return {y * Pow(x, y - 1.0) * seed, Log(x) * result * seed};
        }

        /*
         * With atan2(vertical, horizontal), the first derivative uses
         * the horizontal component. The origin contributes two zeros.
         */
        const auto zero = Float64(0), radius = y * y + x * x;
        const auto valid   = zero < radius;
        const auto divisor = Select(valid, radius, Float64(1));
        return {
            Select(valid, y / divisor * seed, zero),
            Select(valid, zero - x / divisor * seed, zero)};
    });
}

/**
 * @brief Attach the adjoint of an arithmetic instruction to its last word.
 * @param op Original binary operation.
 * @param x Left input.
 * @param y Right input.
 * @param result Rounded output.
 * @return Typed node with its derivative rule.
 * @throws std::logic_error For an unsupported operation or recording error.
 */
Value BinaryRule(Op op, Value x, Value y, Value result) {
    return Detail::Recording::Current().WithPullbacks(
        std::array{x, y}, result, [=](Value g) -> std::vector<Value> {
            switch (op) {
            case Op::ADD: return {g, g};
            case Op::SUB: return {g, Float64(0) - g};
            case Op::MUL: return {y * g, x * g};
            case Op::DIV: return {g / y, Float64(0) - (g * result / y)};
            case Op::REM: return {g, Float64(0)};
            case Op::MIN:
            case Op::MAX: {
                /*
                 * Warp routes ties to the second argument even though
                 * the CPU forward calculation preserves the first bits.
                 */
                const auto zero  = Float64(0);
                const auto first = op == Op::MIN ? x < y : y < x;
                const auto route = [&](Value left, Value right) {
                    return Select(
                        IsNan(x), right, Select(IsNan(y), left, Select(first, left, right)));
                };
                return {route(g, zero), route(zero, g)};
            }
            default: throw std::logic_error("Unknown binary64 derivative");
            }
        });
}

}  // namespace

/**
 * @brief Interpret a low and high u32 word as a binary64 scalar.
 * @param low Low 32 bits, independent of host byte order.
 * @param high Upper 32 bits containing sign and exponent.
 * @return Scoped binary64 snapshot preserving all payload bits.
 * @throws std::logic_error For non-word inputs or invalid scope.
 */
Value AsFloat64(Value low, Value high) {
    auto& graph = Detail::Recording::Current();
    if (graph.Resolve(low).type_ != "u32" || graph.Resolve(high).type_ != "u32") {
        throw std::logic_error("Expected two unsigned 32-bit words");
    }
    const auto anchor = high | UInt(0);
    return graph.Keep(DoubleWords{low, anchor}, anchor);
}

/**
 * @brief Read a binary64 snapshot without a numerical conversion.
 * @param value Typed binary64 node.
 * @return Ordered low and high u32 words.
 * @throws std::logic_error For an invalid snapshot.
 */
std::array<Value, 2> Bits64(Value value) {
    const auto x = Read(value);
    return {x.low_, x.high_};
}

/**
 * @brief Record a double-precision literal without an intermediate float.
 * @param value Binary64 value.
 * @return Typed binary64 node.
 * @throws std::logic_error Outside a recording.
 */
Value Float64(double value) {
    return Pack(Bits(std::bit_cast<std::uint64_t>(value)));
}

/**
 * @brief Widen a floating expression or round a fixed-width integer to double.
 * @param value Scalar expression.
 * @return Typed binary64 snapshot.
 * @throws std::logic_error For an invalid source or scope.
 */
Value Float64(Value value) {
    if (Detail::IsFloat64(value)) {
        (void)Read(value);
        return value;
    }
    if (Detail::IsFloat16(value)) {
        value = Float(value);
    }
    if (Detail::IsInteger(value)) {
        const auto type      = Detail::IntegerTypeOf(value);
        const auto magnitude = Abs(value);
        const bool wide      = type == IntegerType::I64 || type == IntegerType::U64;
        const auto raw =
            Integer(IntegerType::U64, LowWord(magnitude), wide ? HighWord(magnitude) : UInt(0));
        const auto sign = Select(value < Integer(type, 0), UInt(0x80000000u), UInt(0));
        return Pack(Detail::Binary64Integer(raw, sign));
    }
    const auto result = Pack(Detail::Binary64Widen(AsUInt(value)));
    return Detail::Recording::Current().WithPullback(
        value, result, [](Value g) { return Float(g); });
}

/**
 * @brief Read a binary64 element from a low-word-first table or atomic word binding.
 * @param data Table or atomic buffer with packed pairs.
 * @param index Unsigned element offset.
 * @return Typed value or positive zero outside the complete pairs.
 * @throws std::logic_error For invalid bindings, index types or scope.
 */
Value LoadFloat64(Value data, Value index) {
    const auto valid  = index < (WordCount(data) >> UInt(1));
    const auto offset = Select(valid, index * UInt(2), UInt(0));
    return AsFloat64(
        Select(valid, ReadWord(data, offset), UInt(0)),
        Select(valid, ReadWord(data, offset + UInt(1)), UInt(0)));
}

/**
 * @brief Write one binary64 pair to disjoint storage, ignoring out-of-range indices.
 * @param data Atomic word buffer. The two writes are not one atomic transaction.
 * @param index Unsigned element offset owned by the current lane.
 * @param value Binary64 snapshot.
 * @throws std::logic_error For invalid storage, index, value or scope.
 */
void StoreFloat64(Value data, Value index, Value value) {
    const auto [low, high] = Bits64(value);
    If(index < (WordCount(data) >> UInt(1)), [&] {
        const auto offset = index * UInt(2);
        (void)AtomicExchange(data, offset, low);
        (void)AtomicExchange(data, offset + UInt(1), high);
    });
}

namespace Detail {

/**
 * @brief Record cosine and sine with a common argument reduction for rotation nodes.
 * @param angle Input angle in radians.
 * @return Cosine and sine in the input precision.
 * @throws std::logic_error For an unsupported precision or invalid recording.
 */
std::array<Value, 2> AnglePair(Value angle) {
    auto&      graph    = Recording::Current();
    const bool portable = graph.Program().Math() == MathMode::PORTABLE;
#if defined(__APPLE__)
    if (!portable && IsFloat64(angle)) {
        const auto c = Arithmetic(Op::COS, {angle}, true);
        const auto s = Arithmetic(Op::SIN, {angle}, true);
        return {
            graph.WithPullback(angle, c, [=](Value g) { return NativeNegate(s) * g; }),
            graph.WithPullback(angle, s, [=](Value g) { return c * g; })};
    }
    constexpr bool hostPair = true;
#else
    constexpr bool hostPair = false;
#endif
    if ((portable || hostPair) && !IsFloat64(angle) && !IsBinary16(angle) &&
        graph.Resolve(angle).type_ == "f32") {
        const std::array args{angle};
        return {
            graph.Append(Op::COS, "f32", args, kPairedAngle),
            graph.Append(Op::SIN, "f32", args, kPairedAngle)};
    }
    return {Cos(angle), Sin(angle)};
}

/**
 * @brief Identify a binary64 object before type-specific expansion.
 * @param value Candidate handle.
 * @return True for a pair of binary64 words or locals.
 * @throws std::logic_error Outside a recording.
 */
bool IsFloat64(Value value) {
    return Recording::Current().Holds<DoubleWords>(value);
}

/**
 * @brief Attach a new identity to an immutable pair for grouped reverse-mode rules.
 * @param value Original double snapshot.
 * @param zero Shared unsigned zero, allocated before the consecutive run.
 * @return Snapshot whose high word is the next instruction.
 * @throws std::logic_error For an invalid operand or scope.
 */
Value CopyDouble(Value value, Value zero) {
    const auto x    = Read(value);
    const auto high = x.high_ | zero;
    return Recording::Current().Keep(DoubleWords{x.low_, high}, high);
}

/**
 * @brief Round a double to nearest integer with a chosen tie rule.
 * @param value Typed binary64 operand.
 * @param even Round ties to even instead of away from zero.
 * @return Integral-valued binary64 snapshot.
 * @throws std::logic_error For an invalid operand.
 */
Value Round64(Value value, bool even) {
    return Integral(value, Op::TRUNC, true, even);
}

/**
 * @brief Copy a binary64 sign bit with a derivative only for the magnitude source.
 * @param x Magnitude operand.
 * @param y Sign operand.
 * @return Typed binary64 result.
 * @throws std::logic_error For an invalid operand.
 */
Value CopySign64(Value x, Value y) {
    const auto a = Read(x), b = Read(y);
    const auto change = (a.high_ ^ b.high_) & UInt(0x80000000u);
    const auto result = AsFloat64(a.low_, a.high_ ^ change);
    return Recording::Current().WithPullback(
        x, result, [change](Value g) { return Select(change < UInt(1), g, NativeNegate(g)); });
}

/**
 * @brief Interpolate using the Warp CPU order for NaN propagation and the analytic partials.
 * @param a First endpoint.
 * @param b Second endpoint.
 * @param t Weight of the second endpoint.
 * @return Interpolated binary64 value.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Lerp64(Value a, Value b, Value t) {
    /*
     * Both products can be quiet NaNs. The pinned CPU reference keeps
     * the payload of the weighted second endpoint when adding them.
     */
    const auto left        = Float64(1) - t;
    const auto [low, high] = Bits64(b * t + a * left);
    const auto output      = AsFloat64(low, high);
    return Recording::Current().WithPullbacks(std::array{a, b, t}, output, [=](Value g) {
        return std::vector<Value>{g * left, g * t, b * g - a * g};
    });
}

/**
 * @brief Dispatch binary64 operations while keeping a pair of words at every public boundary.
 * @param op Primitive graph operation.
 * @param args Original arguments in graph order.
 * @return A double, comparison, binary32 cast, local or empty assignment.
 * @throws std::logic_error For incompatible or unsupported operands.
 */
Value Float64Op(Op op, std::initializer_list<Value> args) {
    auto&      graph = Recording::Current();
    const auto v     = args.begin();
    const auto x     = v[op == Op::SELECT ? 1 : 0];
    const auto a     = Read(x, op == Op::SET || op == Op::GET);
    switch (op) {
    case Op::LOCAL: {
        const auto low = Local(a.low_), high = Local(a.high_);
        return graph.Keep(DoubleWords{low, high}, high);
    }
    case Op::GET: {
        const auto low = a.low_.Get(), high = a.high_.Get();
        return graph.Keep(DoubleWords{low, high}, high);
    }
    case Op::SET: {
        const auto other = Read(v[1]);
        a.low_.Set(other.low_);
        a.high_.Set(other.high_);
        return {};
    }
    case Op::SELECT: {
        if (graph.Resolve(v[0]).type_ != "bool") {
            throw std::logic_error("Expected a boolean binary64 selection predicate");
        }
        const auto y = v[2], test = v[0];
        const auto result = Pack(Select(test, Raw(x), Raw(y)));
        return graph.WithPullbacks(std::array{x, y}, result, [test](Value g) {
            const auto zero = Float64(0);
            return std::vector<Value>{Select(test, g, zero), Select(test, zero, g)};
        });
    }
    case Op::CAST: {
        const auto result = AsFloat(Binary64Narrow(Raw(x)));
        return graph.WithPullback(x, result, [](Value g) { return Float64(g); });
    }
    case Op::ABS: {
        const auto result = AsFloat64(a.low_, a.high_ & UInt(0x7fffffffu));
        return graph.WithPullback(
            x, result, [x](Value g) { return Select(x < Float64(0), NativeNegate(g), g); });
    }
    case Op::NEG: {
        const auto result = AsFloat64(a.low_, a.high_ ^ UInt(0x80000000u));
        return graph.WithPullback(x, result, [](Value g) { return NativeNegate(g); });
    }
    case Op::ACOS:
    case Op::ASIN:
    case Op::ATAN:
    case Op::ATAN2:
    case Op::CBRT:
    case Op::COS:
    case Op::COSH:
    case Op::ERF:
    case Op::ERFC:
    case Op::ERFCINV:
    case Op::ERFINV:
    case Op::EXP:
    case Op::LOG:
    case Op::LOG10:
    case Op::LOG2:
    case Op::POW:
    case Op::SIN:
    case Op::SINH:
    case Op::TAN:
    case Op::TANH:    return Elementary(op, args);
    case Op::SQRT:    {
        const auto result = Arithmetic(op, args);
        return graph.WithPullback(
            x, result, [result](Value g) { return Float64(0.5) * (Float64(1) / result) * g; });
    }
    case Op::FMA: {
        const auto result = Arithmetic(op, args);
        const auto y      = v[1];
        return graph.WithPullbacks(std::array{x, y, v[2]}, result, [x, y](Value g) {
            return std::vector<Value>{y * g, x * g, g};
        });
    }
    case Op::FLOOR:
    case Op::CEIL:
    case Op::TRUNC: return Integral(x, op, false, false);
    default:        break;
    }
    if (args.size() != 2) {
        throw std::logic_error("Unsupported binary64 operation");
    }
    const auto y = v[1];
    if (op == Op::ADD || op == Op::SUB || op == Op::MUL || op == Op::DIV || op == Op::REM) {
        return BinaryRule(op, x, y, Arithmetic(op, args));
    }
    const auto left = Raw(x), right = Raw(y);
    if (op == Op::LT || op == Op::LE) {
        return Compare(left, right, op == Op::LE);
    }
    if (op == Op::MIN || op == Op::MAX) {
        const auto choose = op == Op::MIN ? x <= y : y <= x;
        const auto result = Pack(Select(choose, left, Select(IsNan(y), left, right)));
        return BinaryRule(op, x, y, result);
    }
    throw std::logic_error("Unsupported binary64 operation");
}

}  // namespace Detail
}  // namespace XOS::Parallix
