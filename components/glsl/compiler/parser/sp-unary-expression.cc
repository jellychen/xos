/**
 * @file sp-unary-expression.cc
 * @brief Parses prefix operators without changing postfix binding strength.
 */

#include "sp-state.h"
#include "sp-value-type.h"
#include <array>
#include <limits>

namespace GLSL {

namespace {

using O = IrOperatorKind;

/**
 * @brief Applies an ordinary prefix operation to one constant component.
 * @param operation Resolved unary operator.
 * @param source Original value.
 * @param result Destination value, which may alias the original component.
 * @return Whether the operation applies to the component's scalar type.
 */
bool FoldUnaryComponent(O operation, const IrConstant& source, IrConstant& result) {
    return std::visit(
        [&](auto value) {
            using T = decltype(value);
            if constexpr (std::is_same_v<T, bool>) {
                if (operation == O::EOpLogicalNot) {
                    result = IrConstant(!value);
                    return true;
                }
            } else if constexpr (std::is_integral_v<T>) {
                if (operation == O::EOpNegative) {
                    if constexpr (std::is_signed_v<T>) {
                        if (value == std::numeric_limits<T>::min()) {
                            result = IrConstant(value);
                            return true;
                        }
                    }
                    result = IrConstant(static_cast<T>(-value));
                    return true;
                }
                if (operation == O::EOpBitwiseNot) {
                    result = IrConstant(static_cast<T>(~value));
                    return true;
                }
            } else if constexpr (std::is_same_v<T, double>) {
                if (operation == O::EOpNegative) {
                    result = IrConstant(-value);
                    return true;
                }
            }
            return false;
        },
        source.GetValue());
}

}

/**
 * @brief Recursively consumes prefix unary operators before widening to binary precedence.
 * @return Unary operation or postfix expression.
 */
IrTyped* ParserState::ParseUnary() {
    using K = LexTokenKind;
    O operation;
    switch (Kind()) {
    case K::PLUS:        operation = O::EOpNull; break;
    case K::MINUS:       operation = O::EOpNegative; break;
    case K::LOGICAL_NOT: operation = O::EOpLogicalNot; break;
    case K::BITWISE_NOT: operation = O::EOpBitwiseNot; break;
    case K::INCREMENT:   operation = O::EOpPreIncrement; break;
    case K::DECREMENT:   operation = O::EOpPreDecrement; break;
    default:             return ParsePostfix();
    }

    const auto depth   = Enter();
    const auto token   = Take();
    auto*      operand = ParseUnary();
    auto*      literal = operand->As<IrConstantUnion>();
    if (operation == O::EOpNull) {
        operand->span_.offset_ = token.lex_.offset_;
        Finish(*operand);
        if (literal != nullptr) {
            literal->literal_ = false;
        }
        return operand;
    }

    if (literal != nullptr && literal->type_.array_sizes_ == nullptr &&
        literal->type_.structure_ == nullptr &&
        (operation == O::EOpNegative || operation == O::EOpBitwiseNot ||
         operation == O::EOpLogicalNot)) {
        const auto       count  = literal->const_array_.Size();
        IrConstantUnion* folded = nullptr;
        if (count == 1) {
            auto  components = literal->const_array_;
            auto& component  = components[0];
            if (FoldUnaryComponent(operation, component, component)) {
                folded = literal;
            }
        } else if (count > 1 && count <= 16 && operation != O::EOpLogicalNot) {
            std::array<IrConstant, 16> values;
            std::size_t                i = 0;
            while (i < count &&
                   FoldUnaryComponent(operation, literal->const_array_[i], values[i])) {
                ++i;
            }
            if (i == count) {
                folded = Constant(literal->type_, values.data(), count, *literal);
            }
        }
        if (folded != nullptr) {
            Locate(*folded, token);
            Finish(*folded);
            folded->literal_ = false;
            return folded;
        }
    }

    auto* result    = Unary(token, operation, *operand, true);
    result->type_   = operand->type_;
    auto& qualifier = result->type_.qualifier_;
    if (qualifier.spec_constant_) {
        qualifier.layout_spec_constant_id_ = IrQualifier{}.layout_spec_constant_id_;
        qualifier.spec_constant_           = SpSpecializationInteger(result->type_.basic_type_) &&
                                   (operation == O::EOpNegative || operation == O::EOpLogicalNot ||
                                    operation == O::EOpBitwiseNot);
        if (!qualifier.spec_constant_) {
            qualifier.storage_ = IrStorageQualifier::EvqTemporary;
        }
    }
    return result;
}

}
