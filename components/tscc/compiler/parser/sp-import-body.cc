/**
 * @file sp-import-body.cc
 * @brief ImportBody recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ImportBody production.
 * @code
 * <ImportBody> ::= <StringLiteral>
 *     | <ImportClause> "from" <StringLiteral>
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::ImportBody(Node* node) {
    if (Peek().kind_ >= K::BREAK_KEYWORD && Peek().kind_ < K::IMPLEMENTS_KEYWORD) {
        Add(node, Expression());
        return;
    }
    if (!At(K::STRING_LITERAL)) {
        Add(node, ImportClause());
        Expect(K::FROM_KEYWORD);
    }
    if (At(K::STRING_LITERAL)) {
        Add(node, Leaf());
    } else {
        Add(node, Expression());
    }
}

}
