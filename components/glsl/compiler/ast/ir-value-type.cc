/**
 * @file ir-value-type.cc
 * @brief Compares exact GLSL value types and element shapes.
 */

#include "ir-value-type.h"
#include "ir-constant-union.h"
#include "ir-spirv.h"
#include "ir-symbol.h"

namespace GLSL {

/**
 * @brief Finds opaque handles nested inside aggregate uniform types.
 * @param type Resource or ordinary data type.
 * @return True if at least one member requires an opaque resource binding.
 */
bool IrContainsResource(const IrType& type) noexcept {
    if (type.basic_type_ == IrBasicType::EbtStruct && type.structure_) {
        for (const auto& member : *type.structure_) {
            if (member.type_ && IrContainsResource(*member.type_)) {
                return true;
            }
        }
        return false;
    }
    return type.tensor_rank_arm_ || type.basic_type_ == IrBasicType::EbtSampler ||
           type.basic_type_ == IrBasicType::EbtAccStruct ||
           type.basic_type_ == IrBasicType::EbtTensorARM ||
           type.basic_type_ == IrBasicType::EbtSpirvType;
}

namespace {

/**
 * @brief Compares sizes conservatively when a specialization expression still has no value.
 * @param left Optional array dimensions on the argument.
 * @param right Optional array dimensions on the declared parameter.
 * @return Whether both shapes have the same known dimensions.
 */
bool SameArray(const IrArraySizes* left, const IrArraySizes* right) noexcept {
    if (left == right) {
        return true;
    }

    if (left == nullptr || right == nullptr || left->sizes_.size() != right->sizes_.size()) {
        return false;
    }

    for (std::size_t i = 0; i < left->sizes_.size(); ++i) {
        const auto& a        = left->sizes_[i];
        const auto& b        = right->sizes_[i];
        const bool  computed = a.size_ == 0 ||
                              (a.node_ != nullptr && a.node_->type_.qualifier_.spec_constant_) ||
                              (b.node_ != nullptr && b.node_->type_.qualifier_.spec_constant_);
        if (a.size_ != b.size_) {
            return false;
        }
        if (computed && a.node_ != b.node_) {
            const auto* x = a.node_ == nullptr ? nullptr : a.node_->As<IrSymbol>();
            const auto* y = b.node_ == nullptr ? nullptr : b.node_->As<IrSymbol>();
            if (x == nullptr || y == nullptr || x->id_ == 0 || x->id_ != y->id_) {
                return false;
            }
        }
    }

    return true;
}

/**
 * @brief Compares one constant parameter of a SPIR-V type by its typed value.
 * @param left Constant argument from the first declaration.
 * @param right Constant argument from the second declaration.
 * @return Whether the lane count and values match.
 */
bool SameSpirvConstant(const IrConstantUnion& left, const IrConstantUnion& right) noexcept {
    if (left.type_.basic_type_ == IrBasicType::EbtVoid ||
        !IrSameValueType(left.type_, right.type_) ||
        left.const_array_.Size() != right.const_array_.Size()) {
        return false;
    }

    for (std::size_t i = 0; i < left.const_array_.Size(); ++i) {
        const auto& a = left.const_array_[i].GetValue();
        const auto& b = right.const_array_[i].GetValue();
        if (const auto* str = std::get_if<const std::string*>(&a); str != nullptr) {
            const auto* other = std::get_if<const std::string*>(&b);
            if (other == nullptr ||
                (*str != *other && (*str == nullptr || *other == nullptr || **str != **other))) {
                return false;
            }
        } else if (a != b) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Compares independently written SPIR-V types by instruction and ordered operands.
 * @param left Optional SPIR-V payload on the first value type.
 * @param right Optional SPIR-V payload on the second value type.
 * @return Whether their SPIR-V type identities agree.
 */
bool SameSpirvType(const IrSpirvType* left, const IrSpirvType* right) noexcept {
    if (left == right) {
        return true;
    }
    if (left == nullptr || right == nullptr || left->spirv_inst_.id_ != right->spirv_inst_.id_ ||
        left->spirv_inst_.set_ != right->spirv_inst_.set_ ||
        left->type_params_.size() != right->type_params_.size()) {
        return false;
    }

    for (std::size_t i = 0; i < left->type_params_.size(); ++i) {
        const auto& a = left->type_params_[i];
        const auto& b = right->type_params_[i];
        if (a.index() != b.index()) {
            return false;
        }
        if (const auto* type = std::get_if<const IrType*>(&a); type != nullptr) {
            if ((*type)->basic_type_ == IrBasicType::EbtVoid ||
                !IrSameValueType(**type, *std::get<const IrType*>(b))) {
                return false;
            }
        } else if (!SameSpirvConstant(
                       *std::get<const IrConstantUnion*>(a),
                       *std::get<const IrConstantUnion*>(b))) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Compares parameterized types declared at different source occurrences.
 * @param left Parameters of the first type, if present.
 * @param right Parameters of the second type, if present.
 * @return Whether the component types and all supplied extents agree.
 */
bool SameParameters(const IrTypeParameters* left, const IrTypeParameters* right) noexcept {
    return left != nullptr && right != nullptr && left->basic_type_ == right->basic_type_ &&
           SameArray(left->array_sizes_, right->array_sizes_) &&
           SameSpirvType(left->spirv_type_, right->spirv_type_);
}

}

/**
 * @brief Compares scalar and compound element shapes independently of array rank.
 * @param argument Type already known for the input expression.
 * @param parameter Required value type.
 * @return Whether the two underlying element types are equal.
 */
bool IrSameValueElement(const IrType& argument, const IrType& parameter) noexcept {
    if (argument.basic_type_ != parameter.basic_type_ ||
        argument.vector_size_ != parameter.vector_size_ ||
        argument.matrix_cols_ != parameter.matrix_cols_ ||
        argument.matrix_rows_ != parameter.matrix_rows_ ||
        argument.vector1_ != parameter.vector1_ ||
        (argument.spirv_type_ != parameter.spirv_type_ &&
         !SameSpirvType(argument.spirv_type_, parameter.spirv_type_)) ||
        (argument.type_parameters_ != parameter.type_parameters_ &&
         !SameParameters(argument.type_parameters_, parameter.type_parameters_)) ||
        argument.coopmat_nv_ != parameter.coopmat_nv_ ||
        argument.coopmat_khr_ != parameter.coopmat_khr_ ||
        argument.coopmat_khr_use_ != parameter.coopmat_khr_use_ ||
        argument.coopmat_khr_use_valid_ != parameter.coopmat_khr_use_valid_ ||
        argument.coopvec_nv_ != parameter.coopvec_nv_ ||
        argument.tensor_rank_arm_ != parameter.tensor_rank_arm_) {
        return false;
    }

    if (argument.basic_type_ == IrBasicType::EbtSampler) {
        const auto& a = argument.sampler_;
        const auto& b = parameter.sampler_;
        return a.type_ == b.type_ && a.dim_ == b.dim_ && a.arrayed_ == b.arrayed_ &&
               a.shadow_ == b.shadow_ && a.ms_ == b.ms_ && a.image_ == b.image_ &&
               a.combined_ == b.combined_ && a.sampler_ == b.sampler_ &&
               a.external_ == b.external_ && a.yuv_ == b.yuv_ && a.tile_qcom_ == b.tile_qcom_;
    }

    return true;
}

/**
 * @brief Compares an exact value type, including its nominal identity and array dimensions.
 * @param argument First value type.
 * @param parameter Second value type.
 * @return Whether both types represent the same value.
 */
bool IrSameValueType(const IrType& argument, const IrType& parameter) noexcept {
    return argument.structure_ == parameter.structure_ &&
           argument.referent_type_ == parameter.referent_type_ &&
           IrSameValueElement(argument, parameter) &&
           SameArray(argument.array_sizes_, parameter.array_sizes_);
}

}
