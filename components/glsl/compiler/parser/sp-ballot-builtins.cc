/**
 * @file sp-ballot-builtins.cc
 * @brief Resolves the ARB and AMD subgroup operations that predate the KHR subgroup family.
 */

#include "sp-state.h"
#include <algorithm>

namespace GLSL {

namespace {

using B = IrBasicType;
using O = IrOperatorKind;

/**
 * @brief Recognizes an ordinary vector or scalar used by a ballot overload.
 * @param type Operand type to check.
 * @param width Required lane count, including one for a scalar.
 * @return Whether the operand has the expected shape.
 */
bool Lanes(const IrType& type, unsigned width) noexcept {
    return type.vector_size_ == width && type.matrix_cols_ == 0 && type.array_sizes_ == nullptr &&
           !type.vector1_ && !type.coopmat_nv_ && !type.coopmat_khr_ && !type.coopvec_nv_ &&
           type.tensor_rank_arm_ == 0;
}

/**
 * @brief AMD one-input arithmetic operations in lexicographic spelling order.
 */
constexpr std::pair<std::string_view, O> kReductions[] = {
    {                       "addInvocationsAMD",                        O::EOpAddInvocations},
    {          "addInvocationsExclusiveScanAMD",           O::EOpAddInvocationsExclusiveScan},
    {"addInvocationsExclusiveScanNonUniformAMD", O::EOpAddInvocationsExclusiveScanNonUniform},
    {          "addInvocationsInclusiveScanAMD",           O::EOpAddInvocationsInclusiveScan},
    {"addInvocationsInclusiveScanNonUniformAMD", O::EOpAddInvocationsInclusiveScanNonUniform},
    {             "addInvocationsNonUniformAMD",              O::EOpAddInvocationsNonUniform},
    {                       "maxInvocationsAMD",                        O::EOpMaxInvocations},
    {          "maxInvocationsExclusiveScanAMD",           O::EOpMaxInvocationsExclusiveScan},
    {"maxInvocationsExclusiveScanNonUniformAMD", O::EOpMaxInvocationsExclusiveScanNonUniform},
    {          "maxInvocationsInclusiveScanAMD",           O::EOpMaxInvocationsInclusiveScan},
    {"maxInvocationsInclusiveScanNonUniformAMD", O::EOpMaxInvocationsInclusiveScanNonUniform},
    {             "maxInvocationsNonUniformAMD",              O::EOpMaxInvocationsNonUniform},
    {                       "minInvocationsAMD",                        O::EOpMinInvocations},
    {          "minInvocationsExclusiveScanAMD",           O::EOpMinInvocationsExclusiveScan},
    {"minInvocationsExclusiveScanNonUniformAMD", O::EOpMinInvocationsExclusiveScanNonUniform},
    {          "minInvocationsInclusiveScanAMD",           O::EOpMinInvocationsInclusiveScan},
    {"minInvocationsInclusiveScanNonUniformAMD", O::EOpMinInvocationsInclusiveScanNonUniform},
    {             "minInvocationsNonUniformAMD",              O::EOpMinInvocationsNonUniform},
};

}

/**
 * @brief Types operands and results of legacy ballot and lane operations.
 * @param call Parsed source call.
 * @param argument First operand, known to exist.
 * @param extensions Active extensions and conversion rules.
 * @return Whether the arguments matched a supported overload.
 */
bool ParserState::ResolveLegacyBallotBuiltin(
    IrAggregate&     call,
    const IrNode&    argument,
    ParserExtensions extensions) {
    const std::string_view name   = call.name_;
    const auto&            first  = static_cast<const IrTyped&>(*argument.GetTarget()).type_;
    const auto             basic  = first.basic_type_;
    const auto             width  = first.vector_size_;
    const auto*            second = argument.GetSibling();
    if (width < 1 || width > 4 || !Lanes(first, width)) {
        return false;
    }

    const bool arb        = (extensions & ARB_SHADER_BALLOT) != 0;
    const bool amd        = (extensions & AMD_SHADER_BALLOT) != 0;
    const bool word       = basic == B::EbtInt || basic == B::EbtUint || basic == B::EbtFloat;
    const auto lane_index = [&](const IrNode& node) {
        const auto& type = static_cast<const IrTyped&>(*node.GetTarget()).type_;
        return Lanes(type, 1) && (type.basic_type_ == B::EbtUint ||
                                  CanPromoteNumeric(type.basic_type_, B::EbtUint, extensions));
    };
    if (arb && name == "ballotARB" && basic == B::EbtBool && width == 1 && second == nullptr) {
        call.op_               = O::EOpBallot;
        call.type_.basic_type_ = B::EbtUint64;
        return true;
    }
    if (arb && word && name == "readFirstInvocationARB" && second == nullptr) {
        call.op_ = O::EOpReadFirstInvocation;
    } else if (
        arb && word && name == "readInvocationARB" && second != nullptr &&
        second->GetSibling() == nullptr && lane_index(*second)) {
        if (static_cast<const IrTyped&>(*second->GetTarget()).type_.basic_type_ != B::EbtUint) {
            const B types[] = {basic, B::EbtUint};
            ConvertCallArguments(call, types, 2, extensions);
        }
        call.op_ = O::EOpReadInvocation;
    } else if (
        amd && name == "mbcntAMD" && basic == B::EbtUint64 && width == 1 && second == nullptr) {
        call.op_               = O::EOpMbcnt;
        call.type_.basic_type_ = B::EbtUint;
        return true;
    } else if (
        amd && word && second != nullptr &&
        (name == "swizzleInvocationsAMD" || name == "swizzleInvocationsMaskedAMD")) {
        const auto& selectors = static_cast<const IrTyped&>(*second->GetTarget()).type_;
        const bool  masked    = name == "swizzleInvocationsMaskedAMD";
        if (second->GetSibling() != nullptr || selectors.basic_type_ != B::EbtUint ||
            !Lanes(selectors, masked ? 3 : 4)) {
            return false;
        }
        call.op_ = masked ? O::EOpSwizzleInvocationsMasked : O::EOpSwizzleInvocations;
    } else if (amd && word && name == "writeInvocationAMD" && second != nullptr) {
        const auto& replacement = static_cast<const IrTyped&>(*second->GetTarget()).type_;
        const auto* lane        = second->GetSibling();
        if (lane == nullptr || lane->GetSibling() != nullptr || !lane_index(*lane) ||
            !Lanes(replacement, width) ||
            (replacement.basic_type_ != basic &&
             !CanPromoteNumeric(replacement.basic_type_, basic, extensions))) {
            return false;
        }
        if (replacement.basic_type_ != basic ||
            static_cast<const IrTyped&>(*lane->GetTarget()).type_.basic_type_ != B::EbtUint) {
            const B types[] = {basic, basic, B::EbtUint};
            ConvertCallArguments(call, types, 3, extensions);
        }
        call.op_ = O::EOpWriteInvocation;
    } else if (
        amd && second == nullptr &&
        (word || basic == B::EbtDouble || basic == B::EbtFloat16 || basic == B::EbtInt16 ||
         basic == B::EbtUint16 || basic == B::EbtInt64 || basic == B::EbtUint64)) {
        const auto* reduction = std::lower_bound(
            std::begin(kReductions),
            std::end(kReductions),
            name,
            [](const auto& entry, std::string_view spelling) { return entry.first < spelling; });
        if (reduction == std::end(kReductions) || reduction->first != name) {
            return false;
        }
        call.op_ = reduction->second;
    } else {
        return false;
    }

    call.type_.basic_type_  = basic;
    call.type_.vector_size_ = width;
    return true;
}

}
