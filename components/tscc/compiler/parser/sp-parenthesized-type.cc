/**
 * @file sp-parenthesized-type.cc
 * @brief ParenthesizedType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ParenthesizedType production.
 * @code
 * <ParenthesizedType> ::= "(" <Type> ")"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ParenthesizedType() {
    auto* node = Begin(K::PARENTHESIZED_TYPE);
    ++index_;
    Add(node, Type());
    Expect(K::CLOSE_PAREN_TOKEN);
    return Finish(node);
}

}
