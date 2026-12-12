/**
 * @file sp-expression-statement.cc
 * @brief Recognizes expression statements and explicit empty statements.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Retains the statement boundary and the trailing semicolon in its span.
 * @return Explicit empty node or one expression wrapped in a statement aggregate.
 */
IrNode* ParserState::ParseExpressionStatement() {
    using K = LexTokenKind;
    if (Kind() == K::SEMICOLON) {
        return Aggregate(Take(), IrSyntaxKind::EMPTY_STATEMENT);
    }

    auto* statement = Aggregate(current_, IrSyntaxKind::EXPRESSION_STATEMENT);
    Attach(*statement, ParseExpression());
    Require(K::SEMICOLON);
    Finish(*statement);
    return statement;
}

}
