/**
 * @file sp-implicit-conversion.cc
 * @brief Applies the profile and version rules for implicit GLSL conversions.
 */

#include "sp-state.h"

namespace GLSL {

namespace {

using B = IrBasicType;

/**
 * @brief Detects the integer, floating-point and cross-family extensions to core promotion.
 * @param from Original component type.
 * @param to Required component type.
 * @param version Effective GLSL or ESSL version.
 * @return Whether explicit-arithmetic-type rules permit the conversion.
 */
bool ExplicitNumericConversion(B from, B to, int version) noexcept {
    const bool small       = from >= B::EbtInt8 && from <= B::EbtUint16;
    const bool ordinary    = from == B::EbtInt || from == B::EbtUint;
    const bool wide        = from == B::EbtInt64 || from == B::EbtUint64;
    const bool narrow_real = from >= B::EbtFloat16 && from <= B::EbtFloatE4M3;
    if (small) {
        return (to >= B::EbtInt && to <= B::EbtUint64) || to == B::EbtFloat16 ||
               to == B::EbtFloat || to == B::EbtDouble ||
               ((from == B::EbtInt8 || from == B::EbtUint8) &&
                (to == B::EbtInt16 || to == B::EbtUint16)) ||
               (from == B::EbtInt8 && to == B::EbtUint8) ||
               (from == B::EbtInt16 && to == B::EbtUint16);
    }
    if (ordinary) {
        return to == B::EbtFloat || to == B::EbtDouble || to == B::EbtInt64 || to == B::EbtUint64 ||
               (from == B::EbtInt && to == B::EbtUint && version >= 400);
    }
    if (wide) {
        return to == B::EbtDouble || (from == B::EbtInt64 && to == B::EbtUint64);
    }
    return (narrow_real && to == B::EbtFloat) ||
           ((narrow_real || from == B::EbtFloat) && to == B::EbtDouble);
}

}

/**
 * @brief Tests the core GLSL numeric conversion rules and their version extensions.
 * @param from Original component type.
 * @param to Required component type.
 * @param extensions Numeric extensions at the source operation.
 * @return Whether the language permits the conversion.
 */
bool ParserState::CanPromoteNumeric(IrBasicType from, IrBasicType to, ParserExtensions extensions)
    const noexcept {
    const bool integer = from == B::EbtInt || from == B::EbtUint;
    if (language_version_ < (essl_ ? 310 : 120)) {
        return false;
    }
    if ((extensions & EXPLICIT_TYPES) != 0 &&
        ExplicitNumericConversion(from, to, language_version_)) {
        return true;
    }
    if (essl_) {
        return (extensions & ESSL_IMPLICIT_CONVERSIONS) != 0 &&
               ((to == B::EbtFloat && integer) || (to == B::EbtUint && from == B::EbtInt));
    }

    const bool narrow_int16 = from == B::EbtInt16 || from == B::EbtUint16;
    const bool narrow_int8  = from == B::EbtInt8 || from == B::EbtUint8;
    const bool nv_types     = (extensions & NV_GPU_SHADER5) != 0;
    const bool has_int16    = (extensions & AMD_GPU_SHADER_INT16) != 0;
    const bool has_half     = (extensions & AMD_GPU_SHADER_HALF_FLOAT) != 0 || nv_types;
    const bool small_int = (narrow_int16 && (has_int16 || nv_types)) || (narrow_int8 && nv_types);
    switch (to) {
    case B::EbtFloat: return integer || small_int || (from == B::EbtFloat16 && has_half);
    case B::EbtDouble:
        return (narrow_int8 && nv_types) ||
               ((integer || from == B::EbtFloat || from == B::EbtInt64 || from == B::EbtUint64 ||
                 (from == B::EbtFloat16 && has_half) || (narrow_int16 && small_int)) &&
                (language_version_ >= 400 || (extensions & ARB_GPU_SHADER_FP64) != 0));
    case B::EbtUint:
        return small_int ||
               (from == B::EbtInt && (language_version_ >= 400 ||
                                      (extensions & (ARB_GPU_SHADER5 | NV_GPU_SHADER5)) != 0));
    case B::EbtInt: return small_int && (from == B::EbtInt16 || from == B::EbtInt8);
    case B::EbtInt64:
        return from == B::EbtInt || (from == B::EbtInt16 && small_int) ||
               (from == B::EbtInt8 && nv_types);
    case B::EbtUint64:  return integer || from == B::EbtInt64 || small_int;
    case B::EbtFloat16: return narrow_int16 && has_int16;
    case B::EbtUint16:  return from == B::EbtInt16 && has_int16;
    default:            return false;
    }
}

/**
 * @brief Applies one-way promotion, preserving the source operand's shape.
 * @param operand Detached expression.
 * @param target Required component type.
 * @param extensions Numeric extensions at the operation.
 * @return Converted value or the original operand.
 */
IrTyped*
ParserState::PromoteNumeric(IrTyped& operand, IrBasicType target, ParserExtensions extensions) {
    const auto from = operand.type_.basic_type_;
    if (from == target || !CanPromoteNumeric(from, target, extensions)) {
        return &operand;
    }
    return ConvertNumeric(operand, target, extensions);
}

/**
 * @brief Types an initializer or return value without changing its shape.
 * @param operand Detached source value.
 * @param target Type of the destination.
 * @param extensions Numeric extensions at the operation.
 * @return Converted value or the original operand.
 */
IrTyped* ParserState::ConvertInitializer(
    IrTyped&         operand,
    const IrType&    target,
    ParserExtensions extensions) {
    const auto& source = operand.type_;
    if (source.basic_type_ == target.basic_type_ || target.array_sizes_ != nullptr ||
        target.coopmat_nv_ || target.coopmat_khr_ || target.coopvec_nv_ ||
        target.tensor_rank_arm_ != 0 || target.vector1_ ||
        source.vector_size_ != target.vector_size_ || source.matrix_cols_ != target.matrix_cols_ ||
        source.matrix_rows_ != target.matrix_rows_) {
        return &operand;
    }

    return PromoteNumeric(operand, target.basic_type_, extensions);
}

/**
 * @brief Converts a pair to the lowest language-supported component type shared by both.
 * @param left Detached left operand.
 * @param right Detached right operand.
 * @param op Operator selecting the conversion rules.
 * @param extensions Numeric extensions at the operation.
 */
void ParserState::PromoteNumericPair(
    IrTyped*&        left,
    IrTyped*&        right,
    IrOperatorKind   op,
    ParserExtensions extensions) {
    using O       = IrOperatorKind;
    const auto& a = left->type_;
    const auto& b = right->type_;
    if (op == O::EOpMul && a.coopvec_nv_ != b.coopvec_nv_ && a.array_sizes_ == nullptr &&
        b.array_sizes_ == nullptr) {
        // Multiplication promotes the scalar to the vector's component type.
        auto*&      scalar = a.coopvec_nv_ ? right : left;
        const auto& vector = a.coopvec_nv_ ? a : b;
        if (scalar->type_.vector_size_ == 1 && scalar->type_.matrix_cols_ == 0 &&
            !scalar->type_.vector1_) {
            scalar = PromoteNumeric(*scalar, vector.basic_type_, extensions);
        }
        return;
    }
    if (a.basic_type_ == b.basic_type_ || a.array_sizes_ != nullptr || b.array_sizes_ != nullptr ||
        a.coopmat_nv_ || b.coopmat_nv_ || a.coopmat_khr_ || b.coopmat_khr_ || a.coopvec_nv_ ||
        b.coopvec_nv_ || a.tensor_rank_arm_ != 0 || b.tensor_rank_arm_ != 0) {
        return;
    }

    switch (op) {
    case O::EOpAdd:
    case O::EOpSub:
    case O::EOpMul:
    case O::EOpDiv:
    case O::EOpMod:
    case O::EOpAnd:
    case O::EOpInclusiveOr:
    case O::EOpExclusiveOr:
    case O::EOpEqual:
    case O::EOpNotEqual:
    case O::EOpLessThan:
    case O::EOpGreaterThan:
    case O::EOpLessThanEqual:
    case O::EOpGreaterThanEqual:
    case O::EOpSequence:         break;
    default:                     return;
    }

    if (CanPromoteNumeric(a.basic_type_, b.basic_type_, extensions)) {
        left = ConvertNumeric(*left, b.basic_type_, extensions);
    } else if (CanPromoteNumeric(b.basic_type_, a.basic_type_, extensions)) {
        right = ConvertNumeric(*right, a.basic_type_, extensions);
    }
}

}
