/**
 * @file sp-for-statement.cc
 * @brief ForStatement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The loop header already owns its initializer. Read the separator and remaining clauses.
 * @code
 * <ForStatement> ::= "for" "(" <Initializer> ";" <OptionalExpression> ";" <OptionalExpression>
 *       ")" <Statement>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::ForStatement(Node* node) {
    Expect(K::SEMICOLON_TOKEN);
    node->never_enters_ = At(K::FALSE_KEYWORD) && Peek(1).kind_ == K::SEMICOLON_TOKEN;
    node->unconditional_ =
        At(K::SEMICOLON_TOKEN) || (At(K::TRUE_KEYWORD) && Peek(1).kind_ == K::SEMICOLON_TOKEN);
    if (!At(K::CLOSE_PAREN_TOKEN)) {
        OptionalExpression(node, K::SEMICOLON_TOKEN);
    }
    Expect(K::SEMICOLON_TOKEN);
    node->has_increment_ = !At(K::CLOSE_PAREN_TOKEN);
    if (node->has_increment_) {
        Add(node, Expression());
    }
    Expect(K::CLOSE_PAREN_TOKEN);
    Add(node, Statement());
    return Finish(node);
}

}
