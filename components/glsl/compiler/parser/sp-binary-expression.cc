/**
 * @file sp-binary-expression.cc
 * @brief Collapses eleven left-recursive glslang productions into one precedence automaton.
 */

#include "sp-state.h"
#include "sp-constant-value.h"
#include "sp-expression-precision.h"
#include "sp-value-type.h"
#include <array>
#include <cstdint>
#include <limits>

namespace GLSL {

namespace {

using K = LexTokenKind;
using O = IrOperatorKind;

/**
 * @brief Binding power and semantic identity for one transition between precedence levels.
 */
struct BinaryRule {
    /**
     * @brief Upstream operator represented by this transition.
     */
    O operation_;

    /**
     * @brief Zero means the token does not occur in a binary production.
     */
    unsigned precedence_;
};

/**
 * @brief Defines precedence from logical-or through multiplicative, in increasing order.
 * @param kind Candidate lookahead after the left operand.
 * @return Rule including its binding power and operator identity.
 */
constexpr BinaryRule Rule(K kind) noexcept {
    switch (kind) {
    case K::LOGICAL_OR:    return {O::EOpLogicalOr, 1};
    case K::LOGICAL_XOR:   return {O::EOpLogicalXor, 2};
    case K::LOGICAL_AND:   return {O::EOpLogicalAnd, 3};
    case K::BITWISE_OR:    return {O::EOpInclusiveOr, 4};
    case K::BITWISE_XOR:   return {O::EOpExclusiveOr, 5};
    case K::BITWISE_AND:   return {O::EOpAnd, 6};
    case K::EQUAL:         return {O::EOpEqual, 7};
    case K::NOT_EQUAL:     return {O::EOpNotEqual, 7};
    case K::LESS:          return {O::EOpLessThan, 8};
    case K::GREATER:       return {O::EOpGreaterThan, 8};
    case K::LESS_EQUAL:    return {O::EOpLessThanEqual, 8};
    case K::GREATER_EQUAL: return {O::EOpGreaterThanEqual, 8};
    case K::SHIFT_LEFT:    return {O::EOpLeftShift, 9};
    case K::SHIFT_RIGHT:   return {O::EOpRightShift, 9};
    case K::PLUS:          return {O::EOpAdd, 10};
    case K::MINUS:         return {O::EOpSub, 10};
    case K::STAR:          return {O::EOpMul, 11};
    case K::SLASH:         return {O::EOpDiv, 11};
    case K::PERCENT:       return {O::EOpMod, 11};
    default:               return {O::EOpNull, 0};
    }
}

/**
 * @brief Evaluates a shift with an in-range count and GLSL's signed right-shift rule.
 * @param op Shift direction.
 * @param left Signed or unsigned value being shifted.
 * @param count Shift distance, or an out-of-range sentinel for an invalid operand.
 * @param result Destination component.
 * @return Whether the count is defined for the operand's width.
 */
template <typename T>
bool FoldShift(O op, T left, unsigned count, IrConstant& result) noexcept {
    using U                  = std::make_unsigned_t<T>;
    constexpr unsigned width = std::numeric_limits<U>::digits;
    if (count >= width) {
        return false;
    }

    const auto bits    = static_cast<std::uint64_t>(static_cast<U>(left));
    auto       shifted = op == O::EOpLeftShift ? bits << count : bits >> count;
    if constexpr (std::is_signed_v<T>) {
        if (op == O::EOpRightShift && left < 0) {
            constexpr auto mask = static_cast<std::uint64_t>(std::numeric_limits<U>::max());
            shifted |= mask ^ (mask >> count);
        }
    }
    result = SpIntegerConstant<T>(shifted);
    return true;
}

/**
 * @brief Evaluates arithmetic on a pair of already decoded scalar components.
 * @param op Operation from the binary precedence table.
 * @param left Left component.
 * @param right Right component with the same representation.
 * @param result Mutable left component, updated when a value is available.
 * @return Whether the operation has a supported constant representation.
 */
template <typename T>
bool FoldArithmetic(O op, T left, T right, IrConstant& result) noexcept {
    // Integer arithmetic wraps at the component width, including signed values.
    using Wide = std::conditional_t<std::is_integral_v<T>, std::uint64_t, T>;
    Wide value;
    switch (op) {
    case O::EOpEqual:             result = IrConstant(left == right); return true;
    case O::EOpNotEqual:          result = IrConstant(left != right); return true;
    case O::EOpLessThan:          result = IrConstant(left < right); return true;
    case O::EOpLessThanEqual:     result = IrConstant(!(left > right)); return true;
    case O::EOpGreaterThan:       result = IrConstant(left > right); return true;
    case O::EOpGreaterThanEqual:  result = IrConstant(!(left < right)); return true;
    case O::EOpAdd:               value = static_cast<Wide>(left) + right; break;
    case O::EOpSub:               value = static_cast<Wide>(left) - right; break;
    case O::EOpMul:
    case O::EOpVectorTimesScalar:
    case O::EOpMatrixTimesScalar: value = static_cast<Wide>(left) * right; break;
    case O::EOpDiv:
        if (right == 0) {
            if constexpr (std::is_same_v<T, double>) {
                const auto infinity = std::numeric_limits<T>::infinity();
                value               = left > 0   ? infinity
                                      : left < 0 ? -infinity
                                                 : std::numeric_limits<T>::quiet_NaN();
            } else {
                value = std::numeric_limits<T>::max();
            }
            break;
        }
        if constexpr (std::is_integral_v<T> && std::is_signed_v<T>) {
            if (left == std::numeric_limits<T>::min() && right == -1) {
                result = IrConstant(left);
                return true;
            }
        }
        value = static_cast<Wide>(left / right);
        break;
    default:
        if constexpr (std::is_integral_v<T>) {
            switch (op) {
            case O::EOpMod:
                if constexpr (std::is_signed_v<T>) {
                    if (right == -1) {
                        result = IrConstant(T{0});
                        return true;
                    }
                }
                value = static_cast<Wide>(right == 0 ? left : left % right);
                break;
            case O::EOpAnd:         value = left & right; break;
            case O::EOpInclusiveOr: value = left | right; break;
            case O::EOpExclusiveOr: value = left ^ right; break;
            default:                return false;
            }
        } else {
            return false;
        }
    }

    if constexpr (std::is_integral_v<T>) {
        result = SpIntegerConstant<T>(value);
    } else {
        result = IrConstant(static_cast<T>(value));
    }
    return true;
}

/**
 * @brief Evaluates component-wise arithmetic for matching numeric payloads.
 * @param op Resolved arithmetic operator.
 * @param left Left scalar component.
 * @param right Right scalar component.
 * @param result Destination component.
 * @param angle_shift_fallback Optional ESSL flag set when an undefined 32-bit shift folds to zero.
 * @return Whether the operation produced a constant.
 */
bool FoldPair(
    O                 op,
    const IrConstant& left,
    const IrConstant& right,
    IrConstant&       result,
    bool*             angle_shift_fallback = nullptr) noexcept {
    const bool shift = op == O::EOpLeftShift || op == O::EOpRightShift;
    if (!shift) {
        // Ordinary GLSL integer literals dominate constant expression parsing.
        // Use the same arithmetic evaluator without variant dispatch for this pair.
        const auto* lhs = std::get_if<int>(&left.GetValue());
        if (lhs != nullptr) {
            if (const auto* rhs = std::get_if<int>(&right.GetValue()); rhs != nullptr) {
                return FoldArithmetic(op, *lhs, *rhs, result);
            }
        }
    }
    unsigned count = 0;
    if (shift && !SpUnsignedComponent(right, count)) {
        count = std::numeric_limits<unsigned>::max();
    }

    return std::visit(
        [&](auto value) {
            using T                = decltype(value);
            constexpr bool integer = std::is_integral_v<T> && !std::is_same_v<T, bool>;
            if constexpr (integer) {
                if (shift) {
                    if (FoldShift(op, value, count, result)) {
                        return true;
                    }
                    if constexpr (std::is_same_v<T, int> || std::is_same_v<T, unsigned>) {
                        // ANGLE folds out-of-range ESSL int and uint shifts to typed zero.
                        if (angle_shift_fallback != nullptr &&
                            (std::holds_alternative<int>(right.GetValue()) ||
                             std::holds_alternative<unsigned>(right.GetValue()))) {
                            result                = IrConstant(T{0});
                            *angle_shift_fallback = true;
                            return true;
                        }
                    }
                    return false;
                }
            }

            if constexpr (integer || std::is_same_v<T, double>) {
                if (const auto* rhs = std::get_if<T>(&right.GetValue())) {
                    return FoldArithmetic(op, value, *rhs, result);
                }
            } else if constexpr (std::is_same_v<T, bool>) {
                if (const auto* rhs = std::get_if<bool>(&right.GetValue())) {
                    switch (op) {
                    case O::EOpEqual:      result = IrConstant(value == *rhs); return true;
                    case O::EOpNotEqual:
                    case O::EOpLogicalXor: result = IrConstant(value != *rhs); return true;
                    case O::EOpLogicalAnd: result = IrConstant(value && *rhs); return true;
                    case O::EOpLogicalOr:  result = IrConstant(value || *rhs); return true;
                    default:               break;
                    }
                }
            }
            return false;
        },
        left.GetValue());
}

/**
 * @brief Reuses the unattached left constant for a folded same-type arithmetic expression.
 * @param op Binary operation.
 * @param left Left expression, still unowned by a syntax parent.
 * @param right Right expression, also still detached.
 * @param angle_shift_fallback Optional ESSL compatibility flag for the current parse.
 * @return Whether the left node now represents the full expression.
 */
bool FoldScalar(
    O                      op,
    IrConstantUnion&       left,
    const IrConstantUnion& right,
    bool*                  angle_shift_fallback = nullptr) noexcept {
    const bool shift      = op == O::EOpLeftShift || op == O::EOpRightShift;
    const bool left_coop  = left.type_.coopmat_khr_ || left.type_.coopmat_nv_;
    const bool right_coop = right.type_.coopmat_khr_ || right.type_.coopmat_nv_;
    if ((!shift && left.type_.basic_type_ != right.type_.basic_type_) ||
        (left_coop != right_coop && op != O::EOpMul) || left.type_.vector_size_ != 1 ||
        right.type_.vector_size_ != 1 || left.type_.array_sizes_ != nullptr ||
        right.type_.array_sizes_ != nullptr || left.const_array_.Size() != 1 ||
        right.const_array_.Size() != 1) {
        return false;
    }

    auto       storage   = left.const_array_;
    auto&      component = storage[0];
    const bool folded    =
        FoldPair(op, component, right.const_array_[0], component, angle_shift_fallback);
    if (folded) {
        if (!left_coop && right_coop) {
            left.type_ = right.type_;
        } else if (std::holds_alternative<bool>(component.GetValue())) {
            left.type_.basic_type_           = IrBasicType::EbtBool;
            left.type_.qualifier_.precision_ = IrPrecisionQualifier::EpqNone;
        } else if (SpInfersNumericPrecision(left.type_.basic_type_) &&
                   !SpUsesLeftShiftPrecision(op) &&
                   left.type_.qualifier_.precision_ == IrPrecisionQualifier::EpqNone) {
            left.type_.qualifier_.precision_ = right.type_.qualifier_.precision_;
        }
        left.literal_ = false;
    }
    return folded;
}

/**
 * @brief Reads the number of flattened components of an ordinary numeric value.
 * @param type Candidate type.
 * @return Component count, or zero for families without an arithmetic fold.
 */
std::size_t NumericWidth(const IrType& type) noexcept {
    using B = IrBasicType;
    if (type.array_sizes_ != nullptr || type.vector1_ || type.coopmat_nv_ || type.coopmat_khr_ ||
        type.coopvec_nv_ || type.tensor_rank_arm_ != 0 || type.basic_type_ < B::EbtFloat ||
        type.basic_type_ > B::EbtUint64) {
        return 0;
    }
    return type.matrix_cols_ == 0 ? type.vector_size_ : type.matrix_cols_ * type.matrix_rows_;
}

/**
 * @brief Evaluates a matrix product with column-major storage and ordered accumulation.
 * @param left Left floating-point constant.
 * @param right Right floating-point constant.
 * @param rows Result row count, including one for a row vector.
 * @param columns Result column count, including one for a column vector.
 * @param inner Common dimension supplying products for each output.
 * @param result Output components.
 * @return Whether both operands had floating-point component storage.
 */
bool FoldProduct(
    const IrConstantUnion& left,
    const IrConstantUnion& right,
    unsigned               rows,
    unsigned               columns,
    unsigned               inner,
    IrConstant*            result) noexcept {
    for (unsigned column = 0; column < columns; ++column) {
        for (unsigned row = 0; row < rows; ++row) {
            double sum = 0.0;
            for (unsigned lane = 0; lane < inner; ++lane) {
                const auto* a =
                    std::get_if<double>(&left.const_array_[lane * rows + row].GetValue());
                const auto* b =
                    std::get_if<double>(&right.const_array_[column * inner + lane].GetValue());
                if (a == nullptr || b == nullptr) {
                    return false;
                }
                sum += *a * *b;
            }
            result[column * rows + row] = IrConstant(sum);
        }
    }
    return true;
}

}

/**
 * @brief Reuses scalar comparison semantics for each component of a relational built-in.
 * @param call Built-in relational call carrying the Boolean result shape.
 * @param left First flattened vector argument.
 * @param right Second flattened vector argument.
 * @return Folded vector or null when the call requires runtime evaluation.
 */
IrConstantUnion* ParserState::FoldVectorComparison(
    const IrAggregate&     call,
    const IrConstantArray& left,
    const IrConstantArray& right) {
    O op = call.op_;
    switch (op) {
    case O::EOpVectorEqual:      op = O::EOpEqual; break;
    case O::EOpVectorNotEqual:   op = O::EOpNotEqual; break;
    case O::EOpLessThan:
    case O::EOpLessThanEqual:
    case O::EOpGreaterThan:
    case O::EOpGreaterThanEqual: break;
    default:                     return nullptr;
    }

    std::array<IrConstant, 4> values;
    const auto                lanes = call.type_.vector_size_;
    if (lanes < 2 || lanes > values.size() || left.Size() != lanes || right.Size() != lanes) {
        return nullptr;
    }
    for (unsigned lane = 0; lane < lanes; ++lane) {
        if (!FoldPair(op, left[lane], right[lane], values[lane])) {
            return nullptr;
        }
    }
    return Constant(call.type_, values.data(), lanes, call);
}

/**
 * @brief Folds vector and matrix arithmetic after resolving its result shape.
 * @param op Source binary operator.
 * @param left Detached left operand.
 * @param right Detached right operand.
 * @return Folded result, or null if the original expression requires an operator.
 */
IrConstantUnion*
ParserState::FoldComposite(O op, const IrConstantUnion& left, const IrConstantUnion& right) {
    const bool shift = op == O::EOpLeftShift || op == O::EOpRightShift;
    if (!shift && left.type_.basic_type_ != right.type_.basic_type_) {
        return nullptr;
    }
    const auto ac = left.const_array_.Size();
    const auto bc = right.const_array_.Size();
    if ((op == O::EOpEqual || op == O::EOpNotEqual) && ac != 0 && ac == bc &&
        SpSameValueType(left.type_, right.type_)) {
        bool equal = true;
        for (std::size_t i = 0; i < ac; ++i) {
            IrConstant component;
            if (!FoldPair(O::EOpEqual, left.const_array_[i], right.const_array_[i], component)) {
                return nullptr;
            }
            if (!std::get<bool>(component.GetValue())) {
                equal = false;
                break;
            }
        }

        IrType type;
        type.basic_type_ = IrBasicType::EbtBool;
        const IrConstant value(op == O::EOpEqual ? equal : !equal);
        auto*            result = Constant(type, &value, 1, left);
        Finish(*result);
        return result;
    }

    if (ac == 0 || bc == 0 || (ac == 1 && bc == 1) || ac != NumericWidth(left.type_) ||
        bc != NumericWidth(right.type_)) {
        return nullptr;
    }

    IrBinary typed(op);
    ResolveBinaryType(typed, left.type_, right.type_);
    std::array<IrConstant, 16> values;
    const auto                 count = NumericWidth(typed.type_);
    if (count == 0 || count > values.size()) {
        return nullptr;
    }

    const bool product = typed.op_ == O::EOpMatrixTimesMatrix ||
                         typed.op_ == O::EOpMatrixTimesVector ||
                         typed.op_ == O::EOpVectorTimesMatrix;
    bool angle_shift_fallback = false;
    if (product) {
        const auto rows    = left.type_.matrix_cols_ == 0 ? 1 : left.type_.matrix_rows_;
        const auto columns = right.type_.matrix_cols_ == 0 ? 1 : right.type_.matrix_cols_;
        const auto inner =
            left.type_.matrix_cols_ == 0 ? left.type_.vector_size_ : left.type_.matrix_cols_;
        if (!FoldProduct(left, right, rows, columns, inner, values.data())) {
            return nullptr;
        }
    } else {
        if ((ac != 1 && ac != count) || (bc != 1 && bc != count)) {
            return nullptr;
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (!FoldPair(
                    typed.op_,
                    left.const_array_[ac == 1 ? 0 : i],
                    right.const_array_[bc == 1 ? 0 : i],
                    values[i],
                    essl_ ? &angle_shift_fallback : nullptr)) {
                return nullptr;
            }
        }
    }

    if (!product) {
        // Component-wise folds retain the operand supplying the result shape.
        // A matrix product constructs a fresh type without a precision qualifier.
        const auto left_precision   = left.type_.qualifier_.precision_;
        const auto right_precision  = right.type_.qualifier_.precision_;
        const bool scalar_broadcast = ac == 1 && bc > 1;
        auto&      precision        = typed.type_.qualifier_.precision_;
        precision                   = scalar_broadcast ? right_precision : left_precision;
        if (SpInfersNumericPrecision(typed.type_.basic_type_) &&
            precision == IrPrecisionQualifier::EpqNone && !shift) {
            precision = scalar_broadcast ? left_precision : right_precision;
        }
    }
    used_angle_shift_fallback_ |= angle_shift_fallback;
    auto* result = Constant(typed.type_, values.data(), count, left);
    Finish(*result);
    return result;
}

/**
 * @brief Lowers physical address arithmetic, folding address constants in the same arena.
 * @param token Source arithmetic or index operator.
 * @param op Addition or subtraction.
 * @param left Detached left operand.
 * @param right Detached right operand.
 * @return Lowered address expression, or null when no supported address operation matches.
 */
IrTyped* ParserState::LowerBufferReferenceMath(
    const ParserToken& token,
    O                  op,
    IrTyped&           left,
    IrTyped&           right) {
    using B              = IrBasicType;
    const bool left_ref  = left.type_.basic_type_ == B::EbtReference;
    const bool right_ref = right.type_.basic_type_ == B::EbtReference;
    if ((token.extensions_ & EXT_BUFFER_REFERENCE2) == 0 || (op != O::EOpAdd && op != O::EOpSub) ||
        (!left_ref && !right_ref) || left.type_.array_sizes_ != nullptr ||
        right.type_.array_sizes_ != nullptr || left.type_.vector_size_ != 1 ||
        right.type_.vector_size_ != 1 || left.type_.matrix_cols_ != 0 ||
        right.type_.matrix_cols_ != 0) {
        return nullptr;
    }

    const auto& reference = left_ref ? left.type_ : right.type_;
    const auto  stride    = BufferReferenceStride(reference);
    if (stride == 0 || (left_ref == right_ref && op == O::EOpAdd) ||
        (!left_ref && op == O::EOpSub)) {
        return nullptr;
    }
    IrType u64;
    u64.basic_type_ = B::EbtUint64;
    IrType i64;
    i64.basic_type_         = B::EbtInt64;
    const auto cast_address = [&](O operation, IrTyped& operand, const IrType& type) -> IrTyped* {
        if (auto* literal = operand.As<IrConstantUnion>();
            literal != nullptr && literal->const_array_.Size() == 1) {
            literal->type_                     = type;
            literal->type_.qualifier_.storage_ = IrStorageQualifier::EvqConst;
            literal->literal_                  = false;
            return literal;
        }
        auto* converted             = Unary(token, operation, operand, false);
        converted->type_            = type;
        converted->type_.qualifier_ = {};
        return converted;
    };
    const auto arithmetic =
        [&](O operation, IrTyped& a, IrTyped& b, const IrType& type) -> IrTyped* {
        if (auto* literal = a.As<IrConstantUnion>(); literal != nullptr) {
            if (const auto* rhs = b.As<IrConstantUnion>();
                rhs != nullptr && FoldScalar(operation, *literal, *rhs)) {
                Finish(*literal);
                return literal;
            }
        }
        auto* value  = Binary(token, operation, a, b);
        value->type_ = type;
        return value;
    };
    if (left_ref && right_ref) {
        auto* a = ConvertNumeric(*cast_address(O::EOpConvPtrToUint64, left, u64), B::EbtInt64, 0);
        auto* b = ConvertNumeric(*cast_address(O::EOpConvPtrToUint64, right, u64), B::EbtInt64, 0);
        auto* bytes = arithmetic(O::EOpSub, *a, *b, i64);
        const IrConstant size(static_cast<long long>(stride));
        return arithmetic(O::EOpDiv, *bytes, *Constant(i64, &size, 1, right), i64);
    }

    auto& index = left_ref ? right : left;
    if (!SpSpecializationInteger(index.type_.basic_type_)) {
        return nullptr;
    }
    // Copy the type before reusing a constant reference node as its integer address.
    const auto       target  = reference;
    auto*            address = cast_address(O::EOpConvPtrToUint64, left_ref ? left : right, u64);
    auto*            signed_index = ConvertNumeric(index, B::EbtInt64, 0);
    auto*            wide_index   = ConvertNumeric(*signed_index, B::EbtUint64, 0);
    const IrConstant size(static_cast<unsigned long long>(stride));
    auto* offset = arithmetic(O::EOpMul, *wide_index, *Constant(u64, &size, 1, index), u64);
    auto* shifted =
        left_ref ? arithmetic(op, *address, *offset, u64) : arithmetic(op, *offset, *address, u64);
    return cast_address(O::EOpConvUint64ToPtr, *shifted, target);
}

/**
 * @brief Reuses one prefix parse and iterates over each left-associated run.
 * @param minimum Lowest precedence admitted at this position.
 * @param prefix Optional completed first postfix expression from declaration disambiguation.
 * @return Left-associated tree. Recursive calls only move to higher precedence levels.
 */
IrTyped* ParserState::ParseBinary(unsigned minimum, IrTyped* prefix) {
    auto* left = prefix != nullptr ? prefix : ParseUnary();
    for (auto rule = Rule(Kind()); rule.precedence_ >= minimum; rule = Rule(Kind())) {
        const auto op    = Take();
        auto*      right = ParseBinary(rule.precedence_ + 1);
        if ((op.extensions_ & EXT_BUFFER_REFERENCE2) != 0 &&
            (rule.operation_ == O::EOpAdd || rule.operation_ == O::EOpSub)) {
            if (auto* lowered = LowerBufferReferenceMath(op, rule.operation_, *left, *right);
                lowered != nullptr) {
                left = lowered;
                continue;
            }
        }
        if (left->type_.basic_type_ != right->type_.basic_type_) {
            PromoteNumericPair(left, right, rule.operation_, op.extensions_);
        }
        if (auto* a = left->As<IrConstantUnion>(); a != nullptr) {
            if (const auto* b = right->As<IrConstantUnion>(); b != nullptr) {
                if (FoldScalar(
                        rule.operation_, *a, *b, essl_ ? &used_angle_shift_fallback_ : nullptr)) {
                    Finish(*left);
                    continue;
                }
                if (auto* folded = FoldComposite(rule.operation_, *a, *b); folded != nullptr) {
                    left = folded;
                    continue;
                }
            }
        }

        auto* combined = Binary(op, rule.operation_, *left, *right);
        ResolveBinaryType(*combined, left->type_, right->type_);
        if (left->type_.qualifier_.precision_ != IrPrecisionQualifier::EpqNone ||
            right->type_.qualifier_.precision_ != IrPrecisionQualifier::EpqNone) {
            combined->type_.qualifier_.precision_ = SpResolveBinaryPrecision(
                combined->type_.basic_type_,
                combined->op_,
                left->type_.qualifier_.precision_,
                *right,
                left);
        }
        if (left->type_.qualifier_.non_uniform_ || right->type_.qualifier_.non_uniform_) {
            combined->type_.qualifier_.non_uniform_ = combined->op_ != O::EOpMatrixTimesMatrix;
        }
        // Specialization arithmetic keeps its expression tree until pipeline creation.
        if (SpSpecializationPair(left->type_.qualifier_, right->type_.qualifier_) &&
            SpSpecializationInteger(left->type_.basic_type_) &&
            SpSpecializationInteger(right->type_.basic_type_)) {
            combined->type_.qualifier_.storage_       = IrStorageQualifier::EvqConst;
            combined->type_.qualifier_.spec_constant_ = true;
        }
        left = combined;
    }

    return left;
}

}
