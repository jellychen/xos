/**
 * @file sp-builtin-constant.cc
 * @brief Evaluates ordinary math built-ins when their inputs are compile-time values.
 */

#include "sp-state.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

namespace GLSL {

namespace {

using O     = IrOperatorKind;
using Lanes = std::array<double, 4>;

/**
 * @brief Evaluates one lane of a scalar or vector math built-in.
 * @param op Mapped built-in operator.
 * @param count Number of arguments.
 * @param x First lane value.
 * @param y Second lane value or zero.
 * @param z Third lane value or zero.
 * @return Component result if the operation supports a constant evaluation.
 */
std::optional<double> FoldLane(O op, unsigned count, double x, double y, double z) {
    constexpr double pi = 3.1415926535897932384626433832795;
    switch (op) {
    case O::EOpRadians:     return x * pi / 180.0;
    case O::EOpDegrees:     return x * 180.0 / pi;
    case O::EOpSin:         return std::sin(x);
    case O::EOpCos:         return std::cos(x);
    case O::EOpTan:         return std::tan(x);
    case O::EOpAsin:        return std::asin(x);
    case O::EOpAcos:        return std::acos(x);
    case O::EOpAtan:        return count == 1 ? std::atan(x) : std::atan2(x, y);
    case O::EOpExp:         return std::exp(x);
    case O::EOpLog:         return std::log(x);
    case O::EOpExp2:        return std::exp2(x);
    case O::EOpLog2:        return std::log2(x);
    case O::EOpSqrt:        return std::sqrt(x);
    case O::EOpInverseSqrt: return 1.0 / std::sqrt(x);
    case O::EOpAbs:         return std::fabs(x);
    case O::EOpSign:        return x == 0.0 ? 0.0 : (x < 0.0 ? -1.0 : 1.0);
    case O::EOpFloor:       return std::floor(x);
    case O::EOpTrunc:       return x > 0.0 ? std::floor(x) : std::ceil(x);
    case O::EOpRound:       return std::floor(0.5 + x);
    case O::EOpRoundEven:   {
        const auto floor = std::floor(x);
        return floor / 2.0 == std::floor(floor / 2.0) ? std::ceil(x - 0.5) : std::floor(x + 0.5);
    }
    case O::EOpCeil:         return std::ceil(x);
    case O::EOpFract:        return x - std::floor(x);
    case O::EOpDPdx:
    case O::EOpDPdxFine:
    case O::EOpDPdxCoarse:
    case O::EOpDPdy:
    case O::EOpDPdyFine:
    case O::EOpDPdyCoarse:
    case O::EOpFwidthFine:
    case O::EOpFwidthCoarse:
    case O::EOpFwidth:       return 0.0;
    case O::EOpPow:          return std::pow(x, y);
    case O::EOpMod:          return x - y * std::floor(x / y);
    case O::EOpMin:          return std::min(x, y);
    case O::EOpMax:          return std::max(x, y);
    case O::EOpClamp:        return std::min(std::max(x, y), z);
    case O::EOpMix:          return x * (1.0 - z) + y * z;
    case O::EOpStep:         return y < x ? 0.0 : 1.0;
    case O::EOpSmoothStep:   {
        const auto t = std::clamp((z - x) / (y - x), 0.0, 1.0);
        return t * t * (3.0 - 2.0 * t);
    }
    default: return std::nullopt;
    }
}

/**
 * @brief Evaluates geometric operations that use more than one lane of an input.
 * @param op Mapped built-in operator.
 * @param input Argument lanes, padded with zeroes.
 * @param width Width of the first argument.
 * @param output Destination lanes.
 * @return Whether the operation was evaluated.
 */
bool FoldGeometry(O op, const std::array<Lanes, 3>& input, unsigned width, Lanes& output) {
    const auto& a   = input[0];
    const auto& b   = input[1];
    const auto& c   = input[2];
    const auto  dot = [width](const Lanes& left, const Lanes& right) {
        double sum = 0.0;
        for (unsigned lane = 0; lane < width; ++lane) {
#ifdef FP_FAST_FMA
            // Keep the same contraction when the native compiler can fuse this accumulation.
            sum = std::fma(left[lane], right[lane], sum);
#else
            sum += left[lane] * right[lane];
#endif
        }
        return sum;
    };

    switch (op) {
    case O::EOpLength:    output[0] = std::sqrt(dot(a, a)); return true;
    case O::EOpNormalize: {
        const double length = std::sqrt(dot(a, a));
        for (unsigned lane = 0; lane < width; ++lane) {
            output[lane] = a[lane] / length;
        }
        return true;
    }
    case O::EOpDistance: {
        double sum = 0.0;
        for (unsigned lane = 0; lane < width; ++lane) {
            const double difference = b[lane] - a[lane];
            sum += difference * difference;
        }
        output[0] = std::sqrt(sum);
        return true;
    }
    case O::EOpDot: output[0] = dot(a, b); return true;
    case O::EOpCross:
        for (unsigned lane = 0; lane < 3; ++lane) {
            const auto next = (lane + 1) % 3;
            const auto last = (lane + 2) % 3;
            // Each constituent product is a separate constant operation.
            const double forward = a[next] * b[last];
            const double reverse = a[last] * b[next];
            output[lane]         = forward - reverse;
        }
        return true;
    case O::EOpFaceForward: {
        const bool front = dot(b, c) < 0.0;
        for (unsigned lane = 0; lane < width; ++lane) {
            output[lane] = front ? a[lane] : -a[lane];
        }
        return true;
    }
    case O::EOpReflect: {
        const double scale = dot(a, b) * 2.0;
        for (unsigned lane = 0; lane < width; ++lane) {
            output[lane] = a[lane] - scale * b[lane];
        }
        return true;
    }
    case O::EOpRefract: {
        const double alignment = dot(a, b);
        const double eta       = c[0];
        const double remaining = 1.0 - eta * eta * (1.0 - alignment * alignment);
        if (remaining < 0.0) {
            return true;
        }
        const double scale = eta * alignment + std::sqrt(remaining);
        for (unsigned lane = 0; lane < width; ++lane) {
            output[lane] = eta * a[lane] - scale * b[lane];
        }
        return true;
    }
    default: return false;
    }
}

/**
 * @brief Folds integer min, max or clamp with optional scalar bounds.
 * @param call Built-in with a resolved integer return type.
 * @param argument First argument.
 * @param values Destination component buffer.
 * @return Whether all the arguments were suitable integer constants.
 */
template <typename T>
bool FoldIntegerBounds(
    const IrAggregate&         call,
    const IrNode*              argument,
    std::array<IrConstant, 4>& values) {
    const unsigned                        arity = call.op_ == O::EOpClamp ? 3 : 2;
    const auto                            width = call.type_.vector_size_;
    std::array<const IrConstantArray*, 3> source{};
    for (unsigned index = 0; index < arity; ++index) {
        const auto* constant = argument == nullptr ? nullptr : argument->As<IrConstantUnion>();
        if (constant == nullptr || constant->type_.basic_type_ != call.type_.basic_type_) {
            return false;
        }
        const auto size = constant->const_array_.Size();
        if (size != 1 && size != width) {
            return false;
        }
        source[index] = &constant->const_array_;
        argument      = argument->GetSibling();
    }
    if (argument != nullptr) {
        return false;
    }

    for (unsigned lane = 0; lane < width; ++lane) {
        const auto component = [&](unsigned index) {
            const auto& components = *source[index];
            return std::get_if<T>(&components[components.Size() == 1 ? 0 : lane].GetValue());
        };
        const auto* x = component(0);
        const auto* y = component(1);
        const auto* z = arity == 3 ? component(2) : nullptr;
        if (x == nullptr || y == nullptr || (arity == 3 && z == nullptr)) {
            return false;
        }
        const auto value = call.op_ == O::EOpMin   ? std::min(*x, *y)
                           : call.op_ == O::EOpMax ? std::max(*x, *y)
                                                   : std::min(std::max(*x, *y), *z);
        values[lane]     = IrConstant(value);
    }
    return true;
}

/**
 * @brief Evaluates signed abs and sign without overflowing at the minimum integer.
 * @param op Resolved unary operation.
 * @param input Flat scalar or vector operand.
 * @param width Number of lanes in the result.
 * @param values Destination lane buffer.
 * @return Whether all components have ordinary signed-integer storage.
 */
bool FoldSignedUnary(
    O                          op,
    const IrConstantArray&     input,
    unsigned                   width,
    std::array<IrConstant, 4>& values) {
    if (input.Size() != width) {
        return false;
    }

    for (unsigned i = 0; i < width; ++i) {
        const auto* lane = std::get_if<int>(&input[i].GetValue());
        if (lane == nullptr) {
            return false;
        }
        const auto value = *lane;
        if (op == O::EOpSign) {
            values[i] = IrConstant((value > 0) - (value < 0));
        } else {
            values[i] =
                IrConstant(value < 0 && value != std::numeric_limits<int>::min() ? -value : value);
        }
    }
    return true;
}

/**
 * @brief Computes Boolean reductions, negation and floating-point classification.
 * @param op Resolved unary operation.
 * @param input Constant argument components.
 * @param values Destination lane buffer.
 * @return Whether the argument and operator admit a Boolean fold.
 */
bool FoldBooleanUnary(O op, const IrConstantArray& input, std::array<IrConstant, 4>& values) {
    if (input.Size() == 0 || input.Size() > values.size()) {
        return false;
    }
    switch (op) {
    case O::EOpIsNan:
    case O::EOpIsInf:
        for (std::size_t i = 0; i < input.Size(); ++i) {
            const auto* value = std::get_if<double>(&input[i].GetValue());
            if (value == nullptr) {
                return false;
            }
            values[i] = IrConstant(op == O::EOpIsNan ? std::isnan(*value) : std::isinf(*value));
        }
        return true;
    case O::EOpAny:
    case O::EOpAll:
    case O::EOpVectorLogicalNot: {
        bool reduced = op == O::EOpAll;
        for (std::size_t i = 0; i < input.Size(); ++i) {
            const auto* value = std::get_if<bool>(&input[i].GetValue());
            if (value == nullptr) {
                return false;
            }
            values[i] = IrConstant(!*value);
            if (op == O::EOpAll) {
                reduced &= *value;
            } else {
                reduced |= *value;
            }
        }
        if (op != O::EOpVectorLogicalNot) {
            values[0] = IrConstant(reduced);
        }
        return true;
    }
    default: return false;
    }
}

}

/**
 * @brief Evaluates constant math calls without allocating argument buffers or intermediate trees.
 * @param call Resolved call.
 * @return Arena-owned result for supported math, or the original call.
 */
IrTyped* ParserState::FoldBuiltinCall(IrAggregate& call) {
    using B                      = IrBasicType;
    const auto width             = call.type_.vector_size_;
    const bool outer             = call.op_ == O::EOpOuterProduct;
    const bool matrix_components = call.op_ == O::EOpMul && call.type_.matrix_cols_ != 0;
    if (!outer && !matrix_components && (call.type_.matrix_cols_ != 0 || width == 0 || width > 4)) {
        return &call;
    }

    const auto* argument = call.GetChild()->GetSibling();
    if (argument == nullptr || argument->As<IrConstantUnion>() == nullptr) {
        return &call;
    }

    if (matrix_components) {
        const auto* next  = argument->GetSibling();
        const auto* right = next == nullptr ? nullptr : next->As<IrConstantUnion>();
        if (right == nullptr || next->GetSibling() != nullptr) {
            return &call;
        }

        // matrixCompMult multiplies corresponding lanes, including on square matrices.
        const auto&                a     = argument->As<IrConstantUnion>()->const_array_;
        const auto&                b     = right->const_array_;
        const auto                 lanes = call.type_.matrix_cols_ * call.type_.matrix_rows_;
        std::array<IrConstant, 16> values;
        if (lanes > values.size() || a.Size() != lanes || b.Size() != lanes) {
            return &call;
        }
        for (unsigned i = 0; i < lanes; ++i) {
            const auto* x = std::get_if<double>(&a[i].GetValue());
            const auto* y = std::get_if<double>(&b[i].GetValue());
            if (x == nullptr || y == nullptr) {
                return &call;
            }
            values[i] = IrConstant(*x * *y);
        }
        return Constant(call.type_, values.data(), lanes, call);
    }

    const auto basic = call.type_.basic_type_;
    if (basic != B::EbtFloat && basic != B::EbtDouble && !(outer && basic == B::EbtFloat16)) {
        const auto&               input = argument->As<IrConstantUnion>()->const_array_;
        std::array<IrConstant, 4> values;
        if (basic == B::EbtInt && (call.op_ == O::EOpAbs || call.op_ == O::EOpSign) &&
            FoldSignedUnary(call.op_, input, width, values)) {
            return Constant(call.type_, values.data(), width, call);
        }
        if (basic == B::EbtBool) {
            const auto* second = argument->GetSibling();
            if (second == nullptr && FoldBooleanUnary(call.op_, input, values)) {
                return Constant(call.type_, values.data(), width, call);
            }
            if (second != nullptr && second->GetSibling() == nullptr) {
                if (const auto* rhs = second->As<IrConstantUnion>(); rhs != nullptr) {
                    if (auto* folded = FoldVectorComparison(call, input, rhs->const_array_);
                        folded != nullptr) {
                        return folded;
                    }
                }
            }
            return &call;
        }

        if ((basic != B::EbtInt && basic != B::EbtUint) ||
            (call.op_ != O::EOpMin && call.op_ != O::EOpMax && call.op_ != O::EOpClamp)) {
            return &call;
        }
        const bool folded = basic == B::EbtInt
                                ? FoldIntegerBounds<int>(call, argument, values)
                                : FoldIntegerBounds<unsigned>(call, argument, values);
        if (folded) {
            return Constant(call.type_, values.data(), width, call);
        }
        return &call;
    }

    std::array<Lanes, 3>    input{};
    std::array<unsigned, 3> widths{};
    unsigned                count  = 0;
    bool                    select = false;
    for (; argument != nullptr && count < input.size(); argument = argument->GetSibling()) {
        const auto* constant = argument->As<IrConstantUnion>();
        if (constant == nullptr || constant->type_.matrix_cols_ != 0 ||
            constant->type_.array_sizes_ != nullptr || constant->const_array_.Size() == 0 ||
            constant->const_array_.Size() > 4) {
            return &call;
        }
        const auto width = static_cast<unsigned>(constant->const_array_.Size());
        widths[count]    = width;
        if (count == 2 && call.op_ == O::EOpMix && constant->type_.basic_type_ == B::EbtBool) {
            for (unsigned lane = 0; lane < width; ++lane) {
                const auto* value = std::get_if<bool>(&constant->const_array_[lane].GetValue());
                if (value == nullptr) {
                    return &call;
                }
                input[count][lane] = *value;
            }
            select = true;
            ++count;
            continue;
        }
        if (constant->type_.basic_type_ != basic) {
            return &call;
        }
        for (unsigned lane = 0; lane < width; ++lane) {
            const auto* value = std::get_if<double>(&constant->const_array_[lane].GetValue());
            if (value == nullptr) {
                return &call;
            }
            input[count][lane] = *value;
        }
        ++count;
    }
    if (argument != nullptr) {
        return &call;
    }
    if (outer) {
        const auto rows = widths[0];
        const auto cols = widths[1];
        if (count != 2 || rows != call.type_.matrix_rows_ || cols != call.type_.matrix_cols_) {
            return &call;
        }
        std::array<IrConstant, 16> matrix;
        for (unsigned column = 0; column < cols; ++column) {
            for (unsigned row = 0; row < rows; ++row) {
                matrix[column * rows + row] = IrConstant(input[0][row] * input[1][column]);
            }
        }
        return Constant(call.type_, matrix.data(), rows * cols, call);
    }

    Lanes output{};
    if (!FoldGeometry(call.op_, input, widths[0], output)) {
        for (unsigned lane = 0; lane < width; ++lane) {
            const auto get = [&](unsigned index) {
                return input[index][widths[index] <= 1 ? 0 : lane];
            };
            const auto result = select ? std::optional<double>(get(2) != 0 ? get(1) : get(0))
                                       : FoldLane(call.op_, count, get(0), get(1), get(2));
            if (!result.has_value()) {
                return &call;
            }
            output[lane] = *result;
        }
    }

    std::array<IrConstant, 4> values;
    for (unsigned lane = 0; lane < width; ++lane) {
        values[lane] = IrConstant(output[lane]);
    }
    return Constant(call.type_, values.data(), width, call);
}

}
