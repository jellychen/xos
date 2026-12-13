/**
 * @file sp-for-of-statement.cc
 * @brief ForOfStatement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The loop header already owns its initializer. Read the separator and remaining clauses.
 * @code
 * <ForOfStatement> ::= "for" <OptionalAwait> "(" <Initializer> "of" <Assignment> ")" <Statement>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::ForOfStatement(Node* node) {
    arena_.Resolve(node, K::FOR_OF_STATEMENT);
    Expect(K::OF_KEYWORD);
    Add(node, Assignment());
    Expect(K::CLOSE_PAREN_TOKEN);
    Add(node, Statement());
    return Finish(node);
}

}
