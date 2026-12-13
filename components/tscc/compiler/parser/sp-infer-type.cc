/**
 * @file sp-infer-type.cc
 * @brief InferType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the InferType production.
 * @code
 * <InferType> ::= "infer" <TypeParameter>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::InferType() {
    auto* node = Begin(K::INFER_TYPE);
    ++index_;
    auto* parameter = Begin(K::TYPE_PARAMETER);
    Add(parameter, Name());
    /*
     * In a parenthesized conditional the extends clause can belong to the
     * surrounding check instead of constraining the inferred variable.
     */
    if (At(K::EXTENDS_KEYWORD)) {
        const auto start   = index_++;
        const auto outer   = flags_;
        const auto errors  = errors_.size();
        const auto pending = pending_error_;
        const auto source  = source_flags_;
        flags_ |= Flags::kDisallowConditionalTypesContext;
        auto* constraint = Type();
        flags_           = outer;
        if (!(outer & Flags::kDisallowConditionalTypesContext) && At(K::QUESTION_TOKEN)) {
            index_ = start;
            errors_.resize(errors);
            pending_error_ = pending;
            source_flags_  = source;
        } else {
            Add(parameter, constraint);
        }
    }
    Add(node, Finish(parameter));
    return Finish(node);
}

}
