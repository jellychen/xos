/**
 * @file sp-value-type.cc
 * @brief Measures the flattened constant representation of GLSL types.
 */

#include "sp-value-type.h"
#include "../ast/ir-typed.h"
#include <limits>

namespace GLSL {

/**
 * @brief Computes the flattened element width and applies each declared array extent.
 * @param type Value type before flattening.
 * @return Component count, or zero for unresolved or nonconstant types.
 */
std::size_t SpConstantComponents(const IrType& type) noexcept {
    using B            = IrBasicType;
    constexpr auto max = std::numeric_limits<std::size_t>::max();
    if (type.coopmat_nv_ || type.coopmat_khr_ || type.coopvec_nv_ || type.tensor_rank_arm_ != 0) {
        return 0;
    }

    std::size_t count = 0;
    if (type.basic_type_ == B::EbtStruct && type.structure_ != nullptr) {
        for (const auto& field : *type.structure_) {
            const auto width = field.type_ == nullptr ? 0 : SpConstantComponents(*field.type_);
            if (width == 0 || count > max - width) {
                return 0;
            }
            count += width;
        }
    } else if (type.basic_type_ >= B::EbtFloat && type.basic_type_ <= B::EbtBool) {
        count = type.matrix_cols_ != 0
                    ? static_cast<std::size_t>(type.matrix_cols_) * type.matrix_rows_
                    : type.vector_size_;
    } else if (type.basic_type_ == B::EbtString) {
        count = 1;
    }

    if (type.array_sizes_ != nullptr) {
        for (const auto& dimension : type.array_sizes_->sizes_) {
            if (dimension.size_ == 0 || count > max / dimension.size_ ||
                (dimension.node_ != nullptr && dimension.node_->type_.qualifier_.spec_constant_)) {
                return 0;
            }
            count *= dimension.size_;
        }
    }
    return count;
}

}
