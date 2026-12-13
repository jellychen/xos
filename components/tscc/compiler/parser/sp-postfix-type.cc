/**
 * @file sp-postfix-type.cc
 * @brief PostfixType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the PostfixType production.
 * @code
 * <PostfixType> ::= <PrimaryType> <TypeSuffix>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::PostfixType() {
    const auto outer = flags_;
    if (!At(K::INFER_KEYWORD) && !At(K::KEY_OF_KEYWORD) && !At(K::READONLY_KEYWORD) &&
        !At(K::UNIQUE_KEYWORD) && !At(K::NEW_KEYWORD) && !At(K::LESS_THAN_TOKEN) &&
        !(At(K::OPEN_PAREN_TOKEN) &&
          Followed(K::OPEN_PAREN_TOKEN, K::CLOSE_PAREN_TOKEN, K::EQUALS_GREATER_THAN_TOKEN))) {
        flags_ &= ~Flags::kDisallowConditionalTypesContext;
    }
    auto* result = TypeSuffix(PrimaryType());
    flags_       = outer;
    return result;
}

}
