/**
 * @file sp-catch-clause.cc
 * @brief CatchClause recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the CatchClause production.
 * @code
 * <CatchClause> ::= "catch" <Block>
 *     | "catch" "(" <VariableDeclaration> ")" <Block>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::CatchClause() {
    auto* node = Begin(K::CATCH_CLAUSE);
    ++index_;
    if (Take(K::OPEN_PAREN_TOKEN)) {
        Add(node, VariableDeclaration());
        Expect(K::CLOSE_PAREN_TOKEN);
    }
    if (At(K::OPEN_BRACE_TOKEN)) {
        Add(node, Block());
    } else {
        Error(1005);
        Add(node, Finish(Begin(K::BLOCK)));
    }
    return Finish(node);
}

}
