/**
 * @file sp-expression-precision.cc
 * @brief Propagates the precision of operations through existing expression nodes.
 */

#include "sp-expression-precision.h"
#include "../ast/ir-nodes.h"
#include <algorithm>

namespace GLSL {

/**
 * @brief Visits unqualified expression subtrees without allocating traversal storage.
 * @param value Starting expression.
 * @param precision Qualifier propagated until a node already specifies its own precision.
 */
void SpPropagatePrecision(IrTyped& value, IrPrecisionQualifier precision) noexcept {
    using B = IrBasicType;
    using K = IrNodeKind;
    using P = IrPrecisionQualifier;
    using R = IrChildRole;
    using S = IrSyntaxKind;
    if (precision == P::EpqNone) {
        return;
    }
    auto* node = &value;
    while (node != nullptr && node->type_.qualifier_.precision_ == P::EpqNone &&
           (SpInfersNumericPrecision(node->type_.basic_type_) ||
            node->type_.basic_type_ == B::EbtFloat16)) {
        node->type_.qualifier_.precision_ = precision;
        switch (node->GetKind()) {
        case K::BINARY: {
            // The grammar bounds right recursion. Iterate along the unbounded left spine.
            auto* right = static_cast<IrTyped*>(node->GetChildTarget(R::RIGHT));
            SpPropagatePrecision(*right, precision);
            node = static_cast<IrTyped*>(node->GetChildTarget(R::LEFT));
            break;
        }
        case K::UNARY:     node = static_cast<IrTyped*>(node->GetChildTarget(R::OPERAND)); break;
        case K::AGGREGATE: {
            const auto syntax = static_cast<const IrAggregate*>(node)->syntax_;
            auto*      child  = node->GetChild();
            if (child != nullptr && (syntax == S::CALL || syntax == S::CONSTRUCTOR)) {
                child = child->GetSibling();
            }
            for (; child != nullptr; child = child->GetSibling()) {
                auto* operand = child->GetTarget();
                if (operand == nullptr || !operand->IsTyped()) {
                    break;
                }
                SpPropagatePrecision(*static_cast<IrTyped*>(operand), precision);
            }
            return;
        }
        case K::SELECTION: {
            auto* other = node->GetChildTarget(R::FALSE_BLOCK);
            if (other != nullptr && other->IsTyped()) {
                SpPropagatePrecision(*static_cast<IrTyped*>(other), precision);
            }
            auto* first = node->GetChildTarget(R::TRUE_BLOCK);
            node = first != nullptr && first->IsTyped() ? static_cast<IrTyped*>(first) : nullptr;
            break;
        }
        default: return;
        }
    }
}

/**
 * @brief Combines the converted operands of an ordinary vector, matrix or array.
 * @param call Constructor expression that survived constant folding.
 */
void SpResolveConstructorPrecision(IrAggregate& call) noexcept {
    using P = IrPrecisionQualifier;
    using S = IrSyntaxKind;
    if (!SpInfersNumericPrecision(call.type_.basic_type_) || call.type_.coopmat_nv_ ||
        call.type_.coopmat_khr_ || call.type_.coopvec_nv_) {
        return;
    }

    auto* first = call.GetChild();
    if (first != nullptr && call.syntax_ == S::CONSTRUCTOR) {
        first = first->GetSibling();
    }
    if (first == nullptr) {
        return;
    }
    const auto& input = static_cast<const IrTyped&>(*first->GetTarget()).type_;
    if (call.op_ == IrOperatorKind::EOpConvNumeric) {
        call.type_.qualifier_.precision_ = input.qualifier_.precision_;
    } else if (first->GetSibling() != nullptr) {
        auto precision = P::EpqNone;
        for (auto* entry = first; entry != nullptr; entry = entry->GetSibling()) {
            const auto& type = static_cast<const IrTyped&>(*entry->GetTarget()).type_;
            precision        = std::max(precision, type.qualifier_.precision_);
        }
        call.type_.qualifier_.precision_ = P::EpqNone;
        SpPropagatePrecision(call, precision);
    }
}

/**
 * @brief Updates an existing unary value during explicit component construction.
 * @param value Constructor component whose scalar domain already matches.
 */
void SpUpdateUnaryPrecision(IrTyped& value) noexcept {
    using O = IrOperatorKind;
    using S = IrSyntaxKind;
    if (!SpInfersNumericPrecision(value.type_.basic_type_)) {
        return;
    }
    const IrNode* operand = nullptr;
    if (value.As<IrUnary>() != nullptr) {
        operand = value.GetChildTarget(IrChildRole::OPERAND);
    } else if (const auto* call = value.As<IrAggregate>();
               call != nullptr && call->syntax_ == S::CALL && call->op_ != O::EOpFunctionCall &&
               (call->op_ < O::EOpBitCastArrayQCOM ||
                call->op_ > O::EOpCompositeExtractCoopMatQCOM)) {
        const auto* first = call->GetChild()->GetSibling();
        if (first != nullptr && first->GetSibling() == nullptr) {
            operand = first->GetTarget();
        }
    }
    if (operand != nullptr) {
        auto& precision = value.type_.qualifier_.precision_;
        precision =
            std::max(precision, static_cast<const IrTyped&>(*operand).type_.qualifier_.precision_);
    }
}

/**
 * @brief Applies numeric precision after result type promotion and before constant folding.
 * @param basic Promoted result type.
 * @param operation Resolved operator.
 * @param left Qualifier on the left operand or declaration.
 * @param right Executable right operand.
 * @param left_value Executable left operand, when represented as an expression.
 * @return Precision of the binary result.
 */
IrPrecisionQualifier SpResolveBinaryPrecision(
    IrBasicType          basic,
    IrOperatorKind       operation,
    IrPrecisionQualifier left,
    IrTyped&             right,
    IrTyped*             left_value) noexcept {
    using O = IrOperatorKind;
    using P = IrPrecisionQualifier;
    if (!SpInfersNumericPrecision(basic)) {
        const auto& type = right.type_;
        if (type.array_sizes_ == nullptr && !type.coopmat_khr_ && !type.coopmat_nv_ &&
            !type.coopvec_nv_ &&
            (type.vector_size_ > 1 || type.vector1_ || type.matrix_cols_ != 0)) {
            // Plain assignment copies the right shape after validation.
            if (operation == O::EOpAssign) {
                return type.qualifier_.precision_;
            }

            // Arithmetic on identical non-core types retains the initial unqualified type.
            if (left_value != nullptr) {
                const auto& lhs = left_value->type_;
                if (lhs.basic_type_ == type.basic_type_ && lhs.vector_size_ == type.vector_size_ &&
                    lhs.vector1_ == type.vector1_ && lhs.matrix_cols_ == type.matrix_cols_ &&
                    lhs.matrix_rows_ == type.matrix_rows_) {
                    return P::EpqNone;
                }
            }

            // Operations on compatible mixed shapes can instead copy the right type.
            switch (operation) {
            case O::EOpAdd:
            case O::EOpSub:
            case O::EOpDiv:
            case O::EOpMod:
            case O::EOpAnd:
            case O::EOpInclusiveOr:
            case O::EOpExclusiveOr:
            case O::EOpAddAssign:
            case O::EOpSubAssign:
            case O::EOpDivAssign:
            case O::EOpModAssign:
            case O::EOpAndAssign:
            case O::EOpInclusiveOrAssign:
            case O::EOpExclusiveOrAssign: return type.qualifier_.precision_;
            default:                      break;
            }
        }
        return P::EpqNone;
    }
    if (SpUsesLeftShiftPrecision(operation)) {
        return left;
    }

    const auto right_precision = right.type_.qualifier_.precision_;
    if (left > right_precision && right_precision == P::EpqNone) {
        SpPropagatePrecision(right, left);
    } else if (right_precision > left && left == P::EpqNone && left_value != nullptr) {
        SpPropagatePrecision(*left_value, right_precision);
    }
    return std::max(left, right_precision);
}

}
