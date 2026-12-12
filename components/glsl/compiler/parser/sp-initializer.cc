/**
 * @file sp-initializer.cc
 * @brief Recognizes assignment initializers and nested brace initializer lists.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Parses and types each brace level from its destination element or field.
 * @param expected Optional type supplied by the declaration or enclosing list.
 * @return Scalar expression, typed aggregate, or folded composite constant.
 */
IrTyped* ParserState::ParseInitializer(const IrType* expected) {
    using K = LexTokenKind;
    if (Kind() != K::LEFT_BRACE) {
        const auto extensions = current_.extensions_;
        auto*      value      = ParseAssignment();
        return expected == nullptr ? value : ConvertInitializer(*value, *expected, extensions);
    }

    const auto    depth = Enter();
    const auto    open  = Take();
    auto*         list  = Aggregate(open, IrSyntaxKind::INITIALIZER_LIST);
    IrType        element;
    const IrType* element_type = nullptr;
    if (expected != nullptr) {
        list->type_ = *expected;
        if (expected->array_sizes_ != nullptr) {
            element      = ArrayElementType(*expected);
            element_type = &element;
        } else if (expected->matrix_cols_ != 0) {
            element.basic_type_  = expected->basic_type_;
            element.vector_size_ = expected->matrix_rows_;
            element_type         = &element;
        } else if (expected->vector_size_ > 1) {
            element.basic_type_ = expected->basic_type_;
            element_type        = &element;
        }
    }
    if (Kind() != K::RIGHT_BRACE) {
        std::size_t slot = 0;
        do {
            const auto* target = element_type;
            if (expected != nullptr && expected->array_sizes_ == nullptr &&
                expected->structure_ != nullptr && slot < expected->structure_->size()) {
                target = (*expected->structure_)[slot].type_;
            }
            Attach(*list, ParseInitializer(target));
            ++slot;
        } while (Match(K::COMMA) && Kind() != K::RIGHT_BRACE);
    }

    Require(K::RIGHT_BRACE);
    Finish(*list);
    if (expected != nullptr && list->GetChild() != nullptr &&
        (expected->array_sizes_ != nullptr || expected->structure_ != nullptr ||
         expected->matrix_cols_ != 0 || expected->vector_size_ > 1)) {
        ResolveConstructor(*list, open.extensions_);
        return FoldConstructor(*list, open.extensions_);
    }
    return list;
}

}
