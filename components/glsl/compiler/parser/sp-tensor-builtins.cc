/**
 * @file sp-tensor-builtins.cc
 * @brief Resolves ARM tensor queries and access operations without temporary argument lists.
 */

#include "sp-state.h"
#include "sp-value-type.h"

namespace GLSL {

namespace {

/**
 * @brief Checks the component and shape of a tensor access operand.
 * @param type Candidate type for a coordinate, data or immediate argument.
 * @return Whether it has one component and no matrix or parameterized dimensions.
 */
bool ScalarElement(const IrType& type) noexcept {
    return type.vector_size_ == 1 && !type.vector1_ && type.matrix_cols_ == 0 &&
           !type.coopmat_khr_ && !type.coopmat_nv_ && !type.coopvec_nv_ &&
           type.tensor_rank_arm_ == 0;
}

}

/**
 * @brief Resolves tensor rank and element type, including the default memory operand mask.
 * @param call Unresolved source call with its argument nodes in source order.
 * @param first Parameterized tensor operand.
 * @param extensions Extensions active at this call site.
 * @return Whether the argument list matched an ARM tensor intrinsic.
 */
bool ParserState::ResolveTensorBuiltin(
    IrAggregate&     call,
    IrNode&          first,
    ParserExtensions extensions) {
    using B = IrBasicType;
    using O = IrOperatorKind;

    const auto& tensor = static_cast<const IrTyped&>(*first.GetTarget()).type_;
    auto*       coord  = first.GetSibling();
    if ((extensions & ARM_TENSORS) == 0 || tensor.array_sizes_ != nullptr ||
        tensor.type_parameters_ == nullptr || coord == nullptr) {
        return false;
    }

    const auto unsigned_immediate = [&](IrNode& node, unsigned& decoded) {
        auto* value = node.GetTarget()->As<IrConstantUnion>();
        if (value == nullptr || !ScalarElement(value->type_) ||
            value->type_.array_sizes_ != nullptr || value->const_array_.Size() != 1) {
            return false;
        }
        const auto basic = value->type_.basic_type_;
        if (!SpSpecializationInteger(basic) ||
            (basic != B::EbtUint && !CanPromoteNumeric(basic, B::EbtUint, extensions))) {
            return false;
        }
        auto components = value->const_array_;
        decoded         = std::visit(
            [](auto raw) -> unsigned {
                using T = decltype(raw);
                if constexpr (std::is_integral_v<T> && !std::is_same_v<T, bool>) {
                    return static_cast<unsigned>(raw);
                }
                return 0;
            },
            components[0].GetValue());
        // Immediate scalar operands have private payloads. Updating the value in place
        // leaves trailing variadic arguments in their original order.
        if (basic != B::EbtUint) {
            components[0]            = IrConstant(decoded);
            value->type_.basic_type_ = B::EbtUint;
        }
        return true;
    };
    const auto& coord_type = static_cast<const IrTyped&>(*coord->GetTarget()).type_;
    if (call.name_ == "tensorSizeARM") {
        unsigned dimension;
        if (coord->GetSibling() != nullptr || !unsigned_immediate(*coord, dimension) ||
            dimension >= tensor.tensor_rank_arm_) {
            return false;
        }
        call.op_               = O::EOpTensorSizeARM;
        call.type_.basic_type_ = B::EbtUint;
        return true;
    }

    const bool  reads  = call.name_ == "tensorReadARM";
    auto*       data   = coord->GetSibling();
    const auto* bounds = coord_type.array_sizes_;
    if ((!reads && call.name_ != "tensorWriteARM") || data == nullptr ||
        !ScalarElement(coord_type) || coord_type.basic_type_ != B::EbtUint || bounds == nullptr ||
        bounds->sizes_.size() != 1 || bounds->sizes_.front().size_ != tensor.tensor_rank_arm_) {
        return false;
    }
    const auto& payload = static_cast<const IrTyped&>(*data->GetTarget()).type_;
    if (!ScalarElement(payload) || payload.basic_type_ != tensor.basic_type_ ||
        (payload.array_sizes_ != nullptr && payload.array_sizes_->sizes_.size() != 1)) {
        return false;
    }

    auto* mask = data->GetSibling();
    if (mask == nullptr) {
        IrType mask_type;
        mask_type.basic_type_ = B::EbtUint;
        const IrConstant value(0u);
        Attach(call, Constant(mask_type, &value, 1, call));
    } else {
        unsigned options;
        if (!unsigned_immediate(*mask, options)) {
            return false;
        }
        const auto* fallback = mask->GetSibling();
        if ((options & 0x2u) != 0) {
            const auto* constant =
                fallback == nullptr ? nullptr : fallback->GetTarget()->As<IrConstantUnion>();
            if (!reads || constant == nullptr ||
                constant->type_.basic_type_ != tensor.basic_type_) {
                return false;
            }
        }
    }
    call.op_                      = reads ? O::EOpTensorReadARM : O::EOpTensorWriteARM;
    call.builtin_output_argument_ = reads ? 2 : IrAggregate::NO_BUILTIN_OUTPUT;
    call.type_.basic_type_        = B::EbtVoid;
    return true;
}

}
