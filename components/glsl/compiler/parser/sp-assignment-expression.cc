/**
 * @file sp-assignment-expression.cc
 * @brief Recognizes right-associated assignment and compound assignment operators.
 */

#include "sp-state.h"
#include "sp-expression-precision.h"
#include "sp-value-type.h"

namespace GLSL {

namespace {

/**
 * @brief Maps only assignment operators. Binary arithmetic is handled by a separate production.
 * @param kind Active lookahead.
 * @return Assignment operator, or EOpNull when the expression is complete.
 */
IrOperatorKind AssignmentOperator(LexTokenKind kind) noexcept {
    using K = LexTokenKind;
    using O = IrOperatorKind;
    switch (kind) {
    case K::ASSIGN:             return O::EOpAssign;
    case K::ADD_ASSIGN:         return O::EOpAddAssign;
    case K::SUBTRACT_ASSIGN:    return O::EOpSubAssign;
    case K::MULTIPLY_ASSIGN:    return O::EOpMulAssign;
    case K::DIVIDE_ASSIGN:      return O::EOpDivAssign;
    case K::MODULO_ASSIGN:      return O::EOpModAssign;
    case K::SHIFT_LEFT_ASSIGN:  return O::EOpLeftShiftAssign;
    case K::SHIFT_RIGHT_ASSIGN: return O::EOpRightShiftAssign;
    case K::AND_ASSIGN:         return O::EOpAndAssign;
    case K::OR_ASSIGN:          return O::EOpInclusiveOrAssign;
    case K::XOR_ASSIGN:         return O::EOpExclusiveOrAssign;
    default:                    return O::EOpNull;
    }
}

/**
 * @brief Detects expression forms that can designate a storage location.
 * @param node Parsed left operand.
 * @return Whether this form can be checked as a writable lvalue by the semantic stage.
 */
bool CanAssign(const IrTyped& node) noexcept {
    if (node.As<IrSymbol>() != nullptr || node.As<IrMethod>() != nullptr) {
        return true;
    }

    const auto* binary = node.As<IrBinary>();
    return binary != nullptr && (binary->op_ == IrOperatorKind::EOpIndexDirect ||
                                 binary->op_ == IrOperatorKind::EOpIndexIndirect ||
                                 binary->op_ == IrOperatorKind::EOpIndexDirectStruct ||
                                 binary->op_ == IrOperatorKind::EOpVectorSwizzle);
}

/**
 * @brief Selects the compound multiply operation for ordinary linear algebra operands.
 * @param left Type of the assigned lvalue.
 * @param right Type of the multiplier.
 * @return Semantic operator, or the ordinary component-wise multiply assignment.
 */
IrOperatorKind MultiplyAssign(const IrType& left, const IrType& right) noexcept {
    using O = IrOperatorKind;
    if (left.basic_type_ != right.basic_type_ || left.array_sizes_ != nullptr ||
        right.array_sizes_ != nullptr) {
        return O::EOpMulAssign;
    }

    if (left.coopvec_nv_ && !right.coopvec_nv_ && right.vector_size_ == 1 &&
        right.matrix_cols_ == 0 && !right.vector1_) {
        return O::EOpVectorTimesScalarAssign;
    }

    if (left.coopmat_khr_ || left.coopmat_nv_) {
        return right.coopmat_khr_ || right.coopmat_nv_ ? O::EOpMulAssign
                                                       : O::EOpMatrixTimesScalarAssign;
    }
    if (left.matrix_cols_ != 0) {
        if (right.matrix_cols_ != 0) {
            return O::EOpMatrixTimesMatrixAssign;
        }
        if (right.vector_size_ == 1 && !right.vector1_) {
            return O::EOpMatrixTimesScalarAssign;
        }
    } else if (left.vector_size_ > 1) {
        if (right.matrix_cols_ != 0) {
            return O::EOpVectorTimesMatrixAssign;
        }
        if (right.vector_size_ == 1 && !right.vector1_) {
            return O::EOpVectorTimesScalarAssign;
        }
    }

    return O::EOpMulAssign;
}

}

/**
 * @brief Preserves binding direction for chains such as a = b += c.
 * @param prefix Optional completed first postfix expression from declaration disambiguation.
 * @return Conditional expression or assignment with its recursive right operand.
 */
IrTyped* ParserState::ParseAssignment(IrTyped* prefix) {
    const auto depth     = Enter();
    auto*      left      = ParseConditional(prefix);
    auto       operation = AssignmentOperator(Kind());
    if (operation == IrOperatorKind::EOpNull) {
        return left;
    }

    if (!CanAssign(*left)) {
        Fail("Assignment requires a writable expression on the left");
    }

    const auto token = Take();
    auto*      right = ParseAssignment();
    using O          = IrOperatorKind;
    if (left->type_.basic_type_ == IrBasicType::EbtReference &&
        (operation == O::EOpAddAssign || operation == O::EOpSubAssign)) {
        if (const auto* symbol = left->As<IrSymbol>(); symbol != nullptr) {
            auto* value = LowerBufferReferenceMath(
                token, operation == O::EOpAddAssign ? O::EOpAdd : O::EOpSub, *left, *right);
            if (value != nullptr) {
                auto* lvalue = arena_.Make<IrSymbol>(
                    symbol->id_,
                    symbol->name_,
                    symbol->stage_,
                    symbol->type_,
                    &symbol->mangled_name_);
                lvalue->location_ = symbol->location_;
                lvalue->span_     = symbol->span_;
                left              = lvalue;
                right             = value;
                operation         = O::EOpAssign;
            }
        }
    }
    if (operation == O::EOpAssign) {
        right = ConvertInitializer(*right, left->type_, token.extensions_);
    } else if (
        operation == O::EOpMulAssign && left->type_.coopvec_nv_ && !right->type_.coopvec_nv_ &&
        right->type_.array_sizes_ == nullptr && right->type_.vector_size_ == 1 &&
        right->type_.matrix_cols_ == 0 && !right->type_.vector1_) {
        right = PromoteNumeric(*right, left->type_.basic_type_, token.extensions_);
    } else if (
        operation != O::EOpLeftShiftAssign && operation != O::EOpRightShiftAssign &&
        left->type_.array_sizes_ == nullptr && !left->type_.coopmat_nv_ &&
        !left->type_.coopmat_khr_ && !left->type_.coopvec_nv_) {
        right = PromoteNumeric(*right, left->type_.basic_type_, token.extensions_);
    }

    const auto resolved                          = operation == IrOperatorKind::EOpMulAssign
                                                       ? MultiplyAssign(left->type_, right->type_)
                                                       : operation;
    auto*      result                            = Binary(token, resolved, *left, *right);
    result->type_                                = left->type_;
    result->type_.qualifier_.non_uniform_        = false;
    result->type_.qualifier_.no_contraction_ =
        resolved == O::EOpAssign && SpAssignmentNoContraction(right->type_);
    result->type_.qualifier_.spirv_by_reference_ = false;
    result->type_.qualifier_.spirv_literal_      = false;
    if (left->type_.qualifier_.precision_ != IrPrecisionQualifier::EpqNone ||
        right->type_.qualifier_.precision_ != IrPrecisionQualifier::EpqNone) {
        result->type_.qualifier_.precision_ = SpResolveBinaryPrecision(
            result->type_.basic_type_, resolved, left->type_.qualifier_.precision_, *right, left);
    }
    return result;
}

}
