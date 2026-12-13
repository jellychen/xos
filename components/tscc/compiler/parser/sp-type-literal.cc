/**
 * @file sp-type-literal.cc
 * @brief TypeLiteral recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TypeLiteral production.
 * @code
 * <TypeLiteral> ::= "{" <Members> "}"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::TypeLiteral() {
    auto* node = Begin(K::TYPE_LITERAL);
    Members(node);
    return Finish(node);
}

}
