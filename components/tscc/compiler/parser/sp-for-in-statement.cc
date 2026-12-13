/**
 * @file sp-for-in-statement.cc
 * @brief ForInStatement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The loop header already owns its initializer. Read the separator and remaining clauses.
 * @code
 * <ForInStatement> ::= "for" "(" <Initializer> "in" <Expression> ")" <Statement>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::ForInStatement(Node* node) {
    arena_.Resolve(node, K::FOR_IN_STATEMENT);
    Expect(K::IN_KEYWORD);
    Add(node, Expression());
    Expect(K::CLOSE_PAREN_TOKEN);
    Add(node, Statement());
    return Finish(node);
}

}
