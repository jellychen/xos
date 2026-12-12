/**
 * @file sp-cooperative-conversion.cc
 * @brief Lowers QCOM array and cooperative matrix conversions to typed value assignments.
 */

#include "sp-expression-precision.h"
#include "sp-state.h"

namespace GLSL {

namespace {

using B = IrBasicType;
using O = IrOperatorKind;

/**
 * @brief Reads the sized or specialization-dependent extent of a plain scalar array.
 * @param type Operand type.
 * @return The sole dimension, or null when the type is outside the array overloads.
 */
const IrArraySize* ScalarArray(const IrType& type) noexcept {
    const auto* shape = type.array_sizes_;
    if (shape == nullptr || shape->sizes_.size() != 1 || type.matrix_cols_ != 0 ||
        type.vector_size_ != 1 || type.vector1_ || type.type_parameters_ != nullptr) {
        return nullptr;
    }
    const auto& dimension = shape->sizes_.front();
    return dimension.size_ != 0 ? &dimension : nullptr;
}

/**
 * @brief Separates specialization expressions from ordinary size syntax retained by the AST.
 * @param dimension Array dimension being validated.
 * @return Expression whose size is finalized at specialization time, if present.
 */
const IrTyped* SpecializationExtent(const IrArraySize& dimension) noexcept {
    const auto* node = dimension.node_;
    return node != nullptr && node->type_.qualifier_.spec_constant_ ? node : nullptr;
}

/**
 * @brief Determines the component storage width supported by QCOM array conversions.
 * @param basic Scalar component type.
 * @return Width in bits, or zero for an unsupported component.
 */
constexpr unsigned Width(B basic) noexcept {
    switch (basic) {
    case B::EbtInt8:
    case B::EbtUint8:   return 8;
    case B::EbtFloat16: return 16;
    case B::EbtInt:
    case B::EbtUint:
    case B::EbtFloat:   return 32;
    default:            return 0;
    }
}

/**
 * @brief Checks the scope and use parameters of a cooperative matrix.
 * @param type Candidate matrix type.
 * @return Whether the type is a supported subgroup-scoped matrix.
 */
bool SubgroupMatrix(const IrType& type) noexcept {
    constexpr unsigned subgroup_scope = 3;
    const auto*        parameters     = type.type_parameters_;
    return type.coopmat_khr_ && type.array_sizes_ == nullptr && type.coopmat_khr_use_valid_ &&
           type.coopmat_khr_use_ <= 2 && parameters != nullptr &&
           parameters->array_sizes_ != nullptr && parameters->array_sizes_->sizes_.size() == 4 &&
           parameters->array_sizes_->sizes_.front().size_ == subgroup_scope;
}

}

/**
 * @brief Converts an output-operand intrinsic into a value and an assignment to that operand.
 * @param call Parsed operation whose children are initially in source argument order.
 * @param first Input array or cooperative matrix.
 * @param extensions Rules for converting the subarray offset to uint.
 * @return Lowered call, with an assignment when the result has an assignable type.
 */
IrTyped* ParserState::LowerCooperativeConversionQCOM(
    IrAggregate&     call,
    const IrNode&    first,
    ParserExtensions extensions) {
    const bool cast      = call.name_ == "bitcastQCOM";
    const bool slice     = call.name_ == "extractSubArrayQCOM";
    const bool construct = call.name_ == "vectorToCoopmatQCOM";
    const bool extract   = call.name_ == "coopmatToVectorQCOM";
    if (!cast && !slice && !construct && !extract) {
        return nullptr;
    }
    auto* second = call.GetChild()->GetSibling()->GetSibling();
    auto* last   = slice && second != nullptr ? second->GetSibling() : second;
    if (last == nullptr || last->GetSibling() != nullptr) {
        return nullptr;
    }

    const auto& source        = static_cast<const IrTyped&>(*first.GetTarget()).type_;
    auto&       destination   = static_cast<IrTyped&>(*last->GetTarget());
    const auto& target        = destination.type_;
    const auto* source_extent = ScalarArray(source);
    const auto* target_extent = ScalarArray(target);
    const auto  from          = source.basic_type_;
    const auto  to            = target.basic_type_;
    if (Width(from) == 0 || Width(to) == 0) {
        return nullptr;
    }

    if (construct) {
        if (source_extent == nullptr || !SubgroupMatrix(target) ||
            (from != to && from != B::EbtUint)) {
            return nullptr;
        }
        call.op_ = O::EOpCompositeConstructCoopMatQCOM;
    } else if (extract) {
        if (target_extent == nullptr || !SubgroupMatrix(source) ||
            (from != to && to != B::EbtUint)) {
            return nullptr;
        }
        // Matrix-use A and B overloads write exactly 32 bytes per invocation.
        constexpr unsigned lanes_bits = 32 * 8;
        const auto         use        = source.coopmat_khr_use_;
        if (use < 2 && SpecializationExtent(*target_extent) == nullptr &&
            target_extent->size_ != lanes_bits / Width(to)) {
            return nullptr;
        }
        call.op_ = O::EOpCompositeExtractCoopMatQCOM;
    } else {
        if (source_extent == nullptr || target_extent == nullptr || Width(from) < 16 ||
            Width(to) < 16) {
            return nullptr;
        }
        if (cast) {
            if (SpecializationExtent(*source_extent) == nullptr &&
                SpecializationExtent(*target_extent) == nullptr &&
                std::uint64_t{source_extent->size_} * Width(from) !=
                    std::uint64_t{target_extent->size_} * Width(to)) {
                return nullptr;
            }
            call.op_ = O::EOpBitCastArrayQCOM;
        } else {
            const auto& offset = static_cast<const IrTyped&>(*second->GetTarget()).type_;
            if (from != to || offset.vector_size_ != 1 || offset.vector1_ ||
                offset.array_sizes_ != nullptr || offset.matrix_cols_ != 0 ||
                offset.type_parameters_ != nullptr) {
                return nullptr;
            }
            if (offset.basic_type_ != B::EbtUint) {
                if (!CanPromoteNumeric(offset.basic_type_, B::EbtUint, extensions)) {
                    return nullptr;
                }
                const B types[] = {from, B::EbtUint, to};
                ConvertCallArguments(call, types, 3, extensions);
            }
            call.op_ = O::EOpExtractSubArrayQCOM;
        }
    }

    // The void intrinsic sees the destination when choosing its evaluation precision.
    if (target_ >= GLSL_TARGET_VULKAN_1_0) {
        call.type_.basic_type_ = B::EbtVoid;
        SpSetBuiltinPrototypePrecision(call, false);
        SpResolveBuiltinPrecision(call);
    }

    // The result borrows the declared dimensions instead of expanding the array payload.
    if (!call.RemoveChild(*last)) {
        Fail("Cooperative conversion destination did not belong to its call");
    }
    call.type_            = target;
    call.type_.qualifier_ = {};

    // Assignment type matching accepts literal dimensions and plain specialization symbols.
    // An operation in an array or matrix dimension leaves the conversion as a standalone node.
    const auto* dimensions =
        construct ? target.type_parameters_->array_sizes_ : target.array_sizes_;
    for (const auto& dimension : dimensions->sizes_) {
        const auto* spec = SpecializationExtent(dimension);
        if (spec != nullptr && spec->As<IrSymbol>() == nullptr) {
            return &call;
        }
    }

    const auto assignment_precision = SpResolveBinaryPrecision(
        to, O::EOpAssign, target.qualifier_.precision_, call, &destination);
    auto* assignment                          = arena_.Make<IrBinary>(O::EOpAssign);
    assignment->type_                         = target;
    assignment->type_.qualifier_.non_uniform_ = false;
    assignment->type_.qualifier_.precision_   = assignment_precision;
    assignment->location_                     = call.location_;
    assignment->span_                         = call.span_;
    Attach(*assignment, &destination, IrChildRole::LEFT);
    Attach(*assignment, &call, IrChildRole::RIGHT);
    return assignment;
}

}
