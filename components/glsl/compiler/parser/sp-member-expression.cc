/**
 * @file sp-member-expression.cc
 * @brief Resolves member indices and vector selector lanes without losing the source span.
 */

#include "sp-state.h"
#include "sp-value-type.h"
#include <array>

namespace GLSL {

namespace {

/**
 * @brief Parses a selector from one GLSL swizzle alphabet and checks each lane.
 * @param text Field spelling after the dot.
 * @param width Number of components in the source vector.
 * @param lanes Destination lane indices.
 * @return Whether the spelling represents a valid selector for this width.
 */
bool Swizzle(std::string_view text, unsigned width, std::array<unsigned, 4>& lanes) noexcept {
    if (text.empty() || text.size() > lanes.size()) {
        return false;
    }

    constexpr std::string_view alphabets[] = {"xyzw", "rgba", "stpq"};
    for (const auto alphabet : alphabets) {
        if (alphabet.find(text.front()) == std::string_view::npos) {
            continue;
        }

        for (std::size_t i = 0; i < text.size(); ++i) {
            const auto lane = alphabet.find(text[i]);
            if (lane >= width) {
                return false;
            }

            lanes[i] = static_cast<unsigned>(lane);
        }
        return true;
    }

    return false;
}

}

/**
 * @brief Makes a generated integer component in the current syntax arena.
 * @param token Source token whose location is carried into the semantic node.
 * @param value Field or swizzle index.
 * @param unsigned_index Whether the field ordinal is an unsigned IR constant.
 * @return Integer IR constant in the same arena.
 */
IrConstantUnion*
ParserState::IndexConstant(const ParserToken& token, unsigned value, bool unsigned_index) {
    IrType type;
    type.basic_type_         = unsigned_index ? IrBasicType::EbtUint : IrBasicType::EbtInt;
    type.qualifier_.storage_ = IrStorageQualifier::EvqConst;
    const auto payload = unsigned_index ? IrConstant(value) : IrConstant(static_cast<int>(value));
    auto*      node    = arena_.MakeConstant(type, payload);
    Locate(*node, token);
    return node;
}

/**
 * @brief Mirrors the semantic roles used by indexing for known fields and swizzles.
 * @param dot Source member-access delimiter.
 * @param field Token identifying the selected field or vector lanes.
 * @param base Receiver with any currently known type.
 * @param implicit Whether this access came from a directly visible block member.
 * @return Typed index when possible, otherwise source member syntax.
 */
IrTyped* ParserState::ResolveMember(
    const ParserToken& dot,
    const ParserToken& field,
    IrTyped&           base,
    bool               implicit) {
    using O          = IrOperatorKind;
    const auto  name = Text(field);
    const auto& type = base.type_;
    const auto* fields =
        type.referent_type_ == nullptr ? type.structure_ : type.referent_type_->structure_;
    if (type.array_sizes_ == nullptr && fields != nullptr) {
        auto*       constant = base.As<IrConstantUnion>();
        std::size_t offset   = 0;
        for (std::size_t i = 0; i < fields->size(); ++i) {
            const auto* member = (*fields)[i].type_;
            std::size_t width  = 0;
            if (constant != nullptr) {
                width = member == nullptr ? 0 : SpConstantComponents(*member);
                if (width == 0 || width > constant->const_array_.Size() - offset) {
                    constant = nullptr;
                }
            }
            if (member == nullptr || member->field_name_ == nullptr ||
                *member->field_name_ != name) {
                if (constant != nullptr) {
                    offset += width;
                }
                continue;
            }

            if (constant != nullptr) {
                auto* result      = ConstantSlice(*member, *constant, offset, width);
                result->location_ = dot.Location();
                Finish(*result);
                return result;
            }

            auto* index   = IndexConstant(field, static_cast<unsigned>(i), implicit);
            auto* access  = Binary(dot, O::EOpIndexDirectStruct, base, *index);
            access->type_ = *member;
            access->type_.qualifier_.no_contraction_ |= type.qualifier_.no_contraction_;
            access->type_.qualifier_.non_uniform_ |= type.qualifier_.non_uniform_;
            return access;
        }
    }

    std::array<unsigned, 4> lanes{};
    if (type.array_sizes_ == nullptr && type.matrix_cols_ == 0 && type.vector_size_ > 1 &&
        Swizzle(name, type.vector_size_, lanes)) {
        if (const auto* constant = base.As<IrConstantUnion>();
            constant != nullptr && constant->const_array_.Size() == type.vector_size_) {
            std::array<IrConstant, 4> values;
            for (std::size_t i = 0; i < name.size(); ++i) {
                values[i] = constant->const_array_[lanes[i]];
            }
            IrType result_type;
            result_type.basic_type_  = type.basic_type_;
            result_type.vector_size_ = static_cast<unsigned>(name.size());
            auto* result             = Constant(result_type, values.data(), name.size(), base);
            result->location_        = dot.Location();
            Finish(*result);
            return result;
        }

        IrTyped* selector;
        if (name.size() == 1) {
            selector = IndexConstant(field, lanes[0]);
        } else {
            auto* indices = Aggregate(field, IrSyntaxKind::NONE, O::EOpSequence);
            for (std::size_t i = 0; i < name.size(); ++i) {
                Attach(*indices, IndexConstant(field, lanes[i]));
            }
            selector = indices;
        }

        const auto operation       = name.size() == 1 ? O::EOpIndexDirect : O::EOpVectorSwizzle;
        auto*      access          = Binary(dot, operation, base, *selector);
        access->type_.basic_type_  = type.basic_type_;
        access->type_.vector_size_ = static_cast<unsigned>(name.size());
        access->type_.qualifier_.precision_      = type.qualifier_.precision_;
        access->type_.qualifier_.no_contraction_ = type.qualifier_.no_contraction_;
        access->type_.qualifier_.non_uniform_    = type.qualifier_.non_uniform_;
        if (type.qualifier_.spec_constant_) {
            access->type_.qualifier_.storage_       = IrStorageQualifier::EvqConst;
            access->type_.qualifier_.spec_constant_ = true;
        }
        return access;
    }

    const auto  basic      = type.basic_type_;
    const auto* call       = base.As<IrAggregate>();
    const auto* symbol     = base.As<IrSymbol>();
    const bool  unresolved = (call != nullptr && call->op_ == O::EOpFunctionCall &&
                             call->resolved_function_ == nullptr) ||
                            (symbol != nullptr && symbol->id_ == 0) ||
                            base.As<IrMethod>() != nullptr;
    if (type.array_sizes_ == nullptr && type.matrix_cols_ == 0 && !type.vector1_ && !unresolved &&
        type.vector_size_ == 1 && !type.coopmat_nv_ && !type.coopmat_khr_ && !type.coopvec_nv_ &&
        type.tensor_rank_arm_ == 0 && !essl_ &&
        (language_version_ >= 420 || (field.extensions_ & ARB_SHADING_LANGUAGE_420PACK) != 0) &&
        (basic >= IrBasicType::EbtFloat && basic <= IrBasicType::EbtBool) &&
        Swizzle(name, 1, lanes)) {
        // Selecting one scalar lane preserves the original expression and lvalue.
        // A longer selector is a splatting constructor, including for specialization constants.
        if (name.size() == 1) {
            Finish(base);
            return &base;
        }
        auto* splat               = Aggregate(dot, IrSyntaxKind::IMPLICIT_CONSTRUCTOR);
        splat->span_.offset_      = base.span_.offset_;
        splat->type_.basic_type_  = basic;
        splat->type_.vector_size_ = static_cast<unsigned>(name.size());
        Attach(*splat, &base);
        Finish(*splat);
        ResolveConstructor(*splat, field.extensions_);
        if (type.qualifier_.spec_constant_) {
            splat->type_.qualifier_.storage_       = IrStorageQualifier::EvqConst;
            splat->type_.qualifier_.spec_constant_ = true;
        }
        return FoldConstructor(*splat, field.extensions_);
    }

    auto* member = arena_.Make<IrMethod>();
    Locate(*member, dot);
    member->method_       = name;
    member->span_.offset_ = base.span_.offset_;
    Finish(*member);
    Attach(*member, &base, IrChildRole::OBJECT);
    return member;
}

}
