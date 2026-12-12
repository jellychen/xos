/**
 * @file sp-builtin-precision.cc
 * @brief Resolves formal, evaluation and result precision for built-in functions.
 */

#include "sp-expression-precision.h"
#include "../ast/ir-nodes.h"
#include <algorithm>
#include <limits>

namespace GLSL {

namespace {

using B = IrBasicType;
using O = IrOperatorKind;
using P = IrPrecisionQualifier;

/**
 * @brief Counts actual arguments that influence a built-in's evaluation precision.
 * @param op Resolved built-in operator.
 * @return Argument limit or an unbounded sentinel for ordinary built-ins.
 */
unsigned PrecisionArguments(O op) noexcept {
    switch (op) {
    case O::EOpBitfieldExtract:
    case O::EOpInterpolateAtCentroid:
    case O::EOpInterpolateAtOffset:
    case O::EOpInterpolateAtSample:             return 1;
    case O::EOpBitfieldInsert:                  return 2;
    case O::EOpDebugPrintf:
    case O::EOpCooperativeMatrixPerElementOpNV:
    case O::EOpCooperativeMatrixReduceNV:
    case O::EOpConstructSaturated:              return 0;
    default:                                    return std::numeric_limits<unsigned>::max();
    }
}

}

/**
 * @brief Applies the precision written on native fixed-width prototypes before folding.
 * @param call Resolved built-in call.
 * @param essl Whether the ESSL overload family is active.
 */
void SpSetBuiltinPrototypePrecision(IrAggregate& call, bool essl) noexcept {
    auto& result = call.type_.qualifier_.precision_;
    auto& formal = call.operation_precision_;
    result       = P::EpqNone;
    if (const auto* first = call.GetChild()->GetSibling(); essl && first != nullptr) {
        const auto& type = static_cast<const IrTyped&>(*first->GetTarget()).type_;
        if (type.basic_type_ == B::EbtSampler) {
            formal = SpEsslSamplerPrecision(type.sampler_);
        }
    }
    switch (call.op_) {
    case O::EOpPackSnorm2x16:
    case O::EOpPackUnorm2x16:
    case O::EOpPackSnorm4x8:
    case O::EOpPackUnorm4x8:
    case O::EOpPackHalf2x16:
    case O::EOpDepthAttachmentReadEXT:   result = P::EpqHigh; break;
    case O::EOpStencilAttachmentReadEXT: result = P::EpqLow; break;
    case O::EOpUnpackHalf2x16:
    case O::EOpUnpackSnorm4x8:
    case O::EOpUnpackUnorm4x8:           result = essl ? P::EpqMedium : P::EpqNone; [[fallthrough]];
    case O::EOpUnpackSnorm2x16:
    case O::EOpUnpackUnorm2x16:
    case O::EOpFloatBitsToInt:
    case O::EOpFloatBitsToUint:
    case O::EOpIntBitsToFloat:
    case O::EOpUintBitsToFloat:          formal = P::EpqHigh; break;
    case O::EOpFindMSB:
    case O::EOpBitFieldReverse:
        if (call.type_.basic_type_ == B::EbtInt || call.type_.basic_type_ == B::EbtUint) {
            formal = P::EpqHigh;
        }
        if (call.op_ != O::EOpFindMSB) {
            break;
        }
        [[fallthrough]];
    case O::EOpFindLSB:
    case O::EOpBitCount:
        if (essl && call.type_.basic_type_ == B::EbtInt) {
            result = P::EpqLow;
        }
        break;
    case O::EOpTextureQuerySize:
    case O::EOpImageQuerySize:   result = essl ? P::EpqHigh : P::EpqNone; break;
    default:                     break;
    }
}

/**
 * @brief Applies precision to the executable form of a built-in, after constant folding.
 * @param call Resolved built-in holding its converted argument sequence.
 */
void SpResolveBuiltinPrecision(IrAggregate& call) noexcept {
    const auto* first      = call.GetChild()->GetSibling();
    const auto  op         = call.op_;
    auto        evaluation = call.operation_precision_;
    unsigned    remaining  = PrecisionArguments(op);
    for (auto* entry = first; entry != nullptr && remaining != 0; entry = entry->GetSibling()) {
        const auto& type = static_cast<const IrTyped&>(*entry->GetTarget()).type_;
        evaluation       = std::max(evaluation, type.qualifier_.precision_);
        --remaining;
    }

    auto result = call.type_.qualifier_.precision_;
    if (first != nullptr &&
        ((op > O::EOpSamplingGuardBegin && op < O::EOpSamplingGuardEnd) || op == O::EOpImageLoad ||
         op == O::EOpImageStore || op == O::EOpImageLoadLod || op == O::EOpImageStoreLod)) {
        result = static_cast<const IrTyped&>(*first->GetTarget()).type_.qualifier_.precision_;
    } else if (result == P::EpqNone && call.type_.basic_type_ != B::EbtBool) {
        result = evaluation;
    }

    call.type_.qualifier_.precision_ = P::EpqNone;
    SpPropagatePrecision(call, evaluation);
    call.operation_precision_        = evaluation;
    call.type_.qualifier_.precision_ = result;
}

}
