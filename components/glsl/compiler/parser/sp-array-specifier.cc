/**
 * @file sp-array-specifier.cc
 * @brief Parses sized and unsized dimensions from outermost to innermost.
 */

#include "sp-state.h"
#include "sp-constant-value.h"
#include <algorithm>

namespace GLSL {

/**
 * @brief Retains size expressions and appends any dimensions inherited from a base type.
 * @param owner Aggregate receiving each explicit source dimension.
 * @param inner Optional preexisting element shape.
 * @return Memory-pool-owned shape metadata linked to the original expressions.
 */
IrArraySizes* ParserState::ParseArraySpecifier(IrAggregate& owner, const IrArraySizes* inner) {
    using K     = LexTokenKind;
    auto* shape = arena_.Make<IrArraySizes>(arena_.Resource());
    do {
        const auto open      = Require(K::LEFT_BRACKET);
        auto*      dimension = Aggregate(open, IrSyntaxKind::ARRAY_DIMENSION);
        IrTyped*   size      = nullptr;
        unsigned   value     = 0;
        if (Kind() != K::RIGHT_BRACKET) {
            size = ParseConditional();
            if (size->type_.qualifier_.spec_constant_) {
                // A direct symbol can supply its default. A computed extent stays
                // symbolic and has the same provisional size as the reference AST.
                value = 1;
                if (const auto* symbol = size->As<IrSymbol>(); symbol != nullptr) {
                    SpUnsignedValue(symbol->const_array_, value);
                }
            } else {
                if (const auto* symbol = size->As<IrSymbol>();
                    symbol && symbol->type_.qualifier_.storage_ != IrStorageQualifier::EvqConst) {
                    Fail("Array size must be a constant integer expression");
                }
                if (const auto* constant = size->As<IrConstantUnion>();
                    constant != nullptr && constant->const_array_.Size() != 0 &&
                    (size->type_.basic_type_ == IrBasicType::EbtInt ||
                     size->type_.basic_type_ == IrBasicType::EbtUint)) {
                    SpUnsignedComponent(constant->const_array_[0], value);
                }
                if (size->As<IrConstantUnion>() &&
                    (!value || size->type_.vector_size_ != 1 || size->type_.array_sizes_)) {
                    Fail("Array size must be a positive scalar integer");
                }
            }
            Attach(*dimension, size);
        }

        Require(K::RIGHT_BRACKET);
        Finish(*dimension);
        Attach(owner, dimension);
        shape->sizes_.push_back({value, size});
    } while (Kind() == K::LEFT_BRACKET && NextKind() != K::LEFT_BRACKET);

    if (inner != nullptr) {
        shape->sizes_.insert(shape->sizes_.end(), inner->sizes_.begin(), inner->sizes_.end());
    }

    if (shape->sizes_.size() > 1 && language_version_ < (essl_ ? 310 : 430)) {
        Fail("Arrays of arrays require GLSL 430 or ESSL 310");
    }
    shape->implicitly_sized_ = shape->sizes_.front().node_ == nullptr;
    return shape;
}

/**
 * @brief Removes the first dimension without editing shared declaration metadata.
 * @param array Array before dereferencing.
 * @return Type of the array's element or nested array.
 */
IrType ParserState::ArrayElementType(const IrType& array) {
    auto        result     = array;
    const auto& dimensions = array.array_sizes_->sizes_;
    result.array_sizes_    = nullptr;
    if (dimensions.size() > 1) {
        auto* remainder = arena_.Make<IrArraySizes>(arena_.Resource());
        remainder->sizes_.assign(dimensions.begin() + 1, dimensions.end());
        remainder->implicitly_sized_ = remainder->sizes_.front().size_ == 0;
        result.array_sizes_          = remainder;
    }
    return result;
}

/**
 * @brief Uses argument count and element shape to fill omitted constructor extents.
 * @param array Constructor type.
 * @param first First constructor argument.
 */
void ParserState::InferConstructorArray(IrType& array, const IrNode* first) {
    if (first == nullptr || array.array_sizes_ == nullptr) {
        return;
    }
    const auto omitted = [](const IrArraySize& dimension) {
        return dimension.size_ == 0 && dimension.node_ == nullptr;
    };
    const auto& original = array.array_sizes_->sizes_;
    if (original.empty() || std::none_of(original.begin(), original.end(), omitted)) {
        return;
    }

    const auto* inner       = static_cast<const IrTyped&>(*first->GetTarget()).type_.array_sizes_;
    const bool  adopt_inner = inner != nullptr && inner->sizes_.size() == original.size() - 1;
    auto*       complete    = arena_.Make<IrArraySizes>(arena_.Resource());
    complete->sizes_        = original;
    if (omitted(original.front())) {
        unsigned count = 0;
        for (auto* argument = first; argument != nullptr; argument = argument->GetSibling()) {
            ++count;
        }
        complete->sizes_.front().size_ = count;
    }
    if (adopt_inner) {
        for (std::size_t i = 1; i < original.size(); ++i) {
            if (omitted(original[i])) {
                complete->sizes_[i] = inner->sizes_[i - 1];
            }
        }
    }
    complete->implicitly_sized_ = complete->sizes_.front().size_ == 0;
    array.array_sizes_          = complete;
}

}
