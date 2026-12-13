/**
 * @file sp-type-predicate.cc
 * @brief TypePredicate recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TypePredicate production.
 * @code
 * <TypePredicate> ::= <Identifier> "is" <Type>
 *     | "this" "is" <Type>
 *     | "asserts" <Identifier>
 *     | "asserts" <Identifier> "is" <Type>
 *     | "asserts" "this" "is" <Type>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::TypePredicate() {
    auto* node = Begin(K::TYPE_PREDICATE);
    if (At(K::ASSERTS_KEYWORD)) {
        Add(node, Leaf());
    }
    Add(node, At(K::THIS_KEYWORD) ? ThisType() : Name());
    if (Take(K::IS_KEYWORD)) {
        Add(node, Type());
    }
    return Finish(node);
}

}
