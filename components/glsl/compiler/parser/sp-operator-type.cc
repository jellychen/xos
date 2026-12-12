/**
 * @file sp-operator-type.cc
 * @brief Resolves scalar, vector and matrix results for built-in GLSL operations.
 */

#include "sp-state.h"

namespace GLSL {

namespace {

/**
 * @brief Tests a width-one numeric operand that has no matrix or array structure.
 * @param type Operand shape.
 * @return Whether the operand broadcasts as a scalar.
 */
bool Scalar(const IrType& type) noexcept {
    return type.matrix_cols_ == 0 && type.vector_size_ == 1 && !type.vector1_;
}

/**
 * @brief Copies the reusable part of a value type without inheriting declaration storage.
 * @param result Operation result.
 * @param shape Scalar, vector or matrix operand supplying its shape.
 */
void CopyShape(IrType& result, const IrType& shape) noexcept {
    result.basic_type_  = shape.basic_type_;
    result.vector_size_ = shape.vector_size_;
    result.vector1_     = shape.vector1_;
    result.matrix_cols_ = shape.matrix_cols_;
    result.matrix_rows_ = shape.matrix_rows_;
}

}

/**
 * @brief Assigns result shape and the specialized multiplication operator where applicable.
 * @param node Binary expression receiving the typed operation.
 * @param left Left operand type.
 * @param right Right operand type.
 */
void ParserState::ResolveBinaryType(
    IrBinary&     node,
    const IrType& left,
    const IrType& right) noexcept {
    using O      = IrOperatorKind;
    using B      = IrBasicType;
    auto& result = node.type_;
    switch (node.op_) {
    case O::EOpLogicalAnd:
    case O::EOpLogicalOr:
    case O::EOpLogicalXor:
    case O::EOpEqual:
    case O::EOpNotEqual:
    case O::EOpLessThan:
    case O::EOpGreaterThan:
    case O::EOpLessThanEqual:
    case O::EOpGreaterThanEqual: result.basic_type_ = B::EbtBool; return;
    default:                     break;
    }

    if (left.array_sizes_ != nullptr || right.array_sizes_ != nullptr ||
        left.basic_type_ == B::EbtVoid || left.tensor_rank_arm_ != 0 ||
        right.tensor_rank_arm_ != 0) {
        return;
    }

    if (left.coopvec_nv_ || right.coopvec_nv_) {
        result            = left.coopvec_nv_ ? left : right;
        result.qualifier_ = {};
        if (node.op_ == O::EOpMul && left.coopvec_nv_ != right.coopvec_nv_) {
            node.op_ = O::EOpVectorTimesScalar;
        }
        return;
    }

    const bool left_coop  = left.coopmat_nv_ || left.coopmat_khr_;
    const bool right_coop = right.coopmat_nv_ || right.coopmat_khr_;
    if (left_coop || right_coop) {
        result            = left_coop ? left : right;
        result.qualifier_ = {};
        if (node.op_ == O::EOpMul && left_coop != right_coop) {
            node.op_ = O::EOpMatrixTimesScalar;
        }
        return;
    }

    if (node.op_ == O::EOpLeftShift || node.op_ == O::EOpRightShift) {
        CopyShape(result, left);
        return;
    }

    if (left.basic_type_ != right.basic_type_) {
        return;
    }

    const bool left_matrix  = left.matrix_cols_ != 0;
    const bool right_matrix = right.matrix_cols_ != 0;
    if (node.op_ == O::EOpMul) {
        if (left_matrix && right_matrix && left.matrix_cols_ == right.matrix_rows_) {
            node.op_ = O::EOpMatrixTimesMatrix;
            CopyShape(result, left);
            result.matrix_cols_ = right.matrix_cols_;
            return;
        }

        if (left_matrix && !Scalar(right) && !right_matrix &&
            left.matrix_cols_ == right.vector_size_) {
            node.op_ = O::EOpMatrixTimesVector;
            CopyShape(result, right);
            result.vector_size_ = left.matrix_rows_;
            return;
        }

        if (right_matrix && !Scalar(left) && !left_matrix &&
            left.vector_size_ == right.matrix_rows_) {
            node.op_ = O::EOpVectorTimesMatrix;
            CopyShape(result, left);
            result.vector_size_ = right.matrix_cols_;
            return;
        }

        if (!Scalar(left) && Scalar(right)) {
            node.op_ = left_matrix ? O::EOpMatrixTimesScalar : O::EOpVectorTimesScalar;
        } else if (Scalar(left) && !Scalar(right)) {
            node.op_ = right_matrix ? O::EOpMatrixTimesScalar : O::EOpVectorTimesScalar;
        }
    }

    if (Scalar(left)) {
        CopyShape(result, right);
    } else if (
        Scalar(right) ||
        (left.vector_size_ == right.vector_size_ && left.matrix_cols_ == right.matrix_cols_ &&
         left.matrix_rows_ == right.matrix_rows_)) {
        CopyShape(result, left);
    }
}

}
