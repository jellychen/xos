/**
 * @file sp-rest-type.cc
 * @brief RestType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the RestType production.
 * @code
 * <RestType> ::= "..." <Type>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::RestType() {
    auto* node  = Begin(K::REST_TYPE);
    node->text_ = Peek().text_;
    ++index_;
    auto* type = Type();
    Add(node, At(K::QUESTION_TOKEN) ? JSDocNullableType(type) : type);
    return Finish(node);
}

}
