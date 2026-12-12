/**
 * @file sp-subscript.cc
 * @brief Retains the result shape of array, matrix and vector subscripts.
 */

#include "sp-state.h"
#include "sp-constant-value.h"
#include "sp-value-type.h"
#include <algorithm>
#include <limits>

namespace GLSL {

/**
 * @brief Removes the outermost array dimension or returns a matrix column or vector component.
 * @param node Index expression receiving the result shape.
 * @param base Type of the indexed value.
 */
void ParserState::ResolveSubscript(IrBinary& node, const IrType& base) {
    if (base.array_sizes_ != nullptr && !base.array_sizes_->sizes_.empty()) {
        if (base.qualifier_.per_view_nv_ &&
            base.qualifier_.built_in_ != IrBuiltInVariable::EbvNone &&
            base.array_sizes_->sizes_.size() == 1 && base.array_sizes_->sizes_.front().size_ == 0) {
            // Indexing an unsized builtin per-view slice establishes a bound
            // on the shared parent field's inner dimension.
            using R              = IrChildRole;
            const auto* view     = node.GetChildTarget(R::LEFT)->As<IrBinary>();
            const auto* index    = static_cast<const IrTyped*>(node.GetChildTarget(R::RIGHT));
            unsigned    position = 0;
            if (view != nullptr &&
                (view->op_ == IrOperatorKind::EOpIndexDirect ||
                 view->op_ == IrOperatorKind::EOpIndexIndirect) &&
                SpUnsignedLiteral(index, position) &&
                position < std::numeric_limits<unsigned>::max()) {
                const auto* parent = static_cast<const IrTyped*>(view->GetChildTarget(R::LEFT));
                auto*       array  = parent->type_.array_sizes_;
                if (array != nullptr && array->sizes_.size() == 2) {
                    auto& inner = array->sizes_[1].size_;
                    inner       = std::max(inner, position + 1);
                }
            }
        }
        node.type_ = ArrayElementType(base);
    } else if (base.matrix_cols_ != 0) {
        node.type_.basic_type_  = base.basic_type_;
        node.type_.vector_size_ = base.matrix_rows_;
    } else if (
        base.vector_size_ > 1 || base.vector1_ || base.coopmat_khr_ || base.coopmat_nv_ ||
        base.coopvec_nv_) {
        node.type_.basic_type_ = base.basic_type_;
        node.type_.spirv_type_ = base.spirv_type_;
    } else {
        return;
    }

    const auto* index = static_cast<const IrTyped*>(node.GetChildTarget(IrChildRole::RIGHT));
    auto&       out   = node.type_.qualifier_;
    out               = base.qualifier_;
    out.layout_spec_constant_id_ = IrQualifier{}.layout_spec_constant_id_;
    out.spec_constant_           = SpSpecializationPair(base.qualifier_, index->type_.qualifier_);
    out.non_uniform_ = base.qualifier_.non_uniform_ || index->type_.qualifier_.non_uniform_;
    out.storage_ =
        out.spec_constant_ ? IrStorageQualifier::EvqConst : IrStorageQualifier::EvqTemporary;
}

/**
 * @brief Extracts column-major components from an indexed compile-time value.
 * @param token Source opening bracket.
 * @param base Indexed expression.
 * @param index Compile-time integer candidate.
 * @return Folded element, component or column when the offset is known.
 */
IrConstantUnion*
ParserState::FoldSubscript(const ParserToken& token, const IrTyped& base, const IrTyped& index) {
    const auto* constant = base.As<IrConstantUnion>();
    const auto& type     = base.type_;
    unsigned    position;
    if (constant == nullptr || !SpUnsignedLiteral(&index, position)) {
        return nullptr;
    }

    if (type.array_sizes_ != nullptr && !type.array_sizes_->sizes_.empty()) {
        const auto bound = type.array_sizes_->sizes_.front().size_;
        const auto count = constant->const_array_.Size();
        if (position >= bound || count == 0 || count % bound != 0) {
            return nullptr;
        }
        const auto width = count / bound;
        auto* result = ConstantSlice(ArrayElementType(type), *constant, position * width, width);
        result->location_ = token.Location();
        Finish(*result);
        return result;
    }

    const bool matrix_splat =
        (type.coopmat_nv_ || type.coopmat_khr_) && constant->const_array_.Size() == 1;
    if (matrix_splat || (type.coopvec_nv_ && position < constant->const_array_.Size())) {
        // Cooperative matrix splats keep one payload component, while vectors are flattened.
        IrType component;
        component.basic_type_ = type.basic_type_;
        component.spirv_type_ = type.spirv_type_;
        component.qualifier_.precision_ = type.qualifier_.precision_;
        auto* result          = ConstantSlice(component, *constant, matrix_splat ? 0 : position, 1);
        result->location_     = token.Location();
        Finish(*result);
        return result;
    }

    const auto bound = type.matrix_cols_ != 0 ? type.matrix_cols_ : type.vector_size_;
    const auto width = type.matrix_cols_ != 0 ? type.matrix_rows_ : 1u;
    if (bound <= 1 || position >= bound || width == 0 || width > 4 ||
        constant->const_array_.Size() != bound * width) {
        return nullptr;
    }

    IrType result_type;
    result_type.basic_type_  = type.basic_type_;
    result_type.vector_size_ = width;
    result_type.qualifier_.precision_ = type.qualifier_.precision_;
    auto* result             = ConstantSlice(result_type, *constant, position * width, width);
    result->location_        = token.Location();
    Finish(*result);
    return result;
}

}
