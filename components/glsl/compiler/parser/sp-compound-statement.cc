/**
 * @file sp-compound-statement.cc
 * @brief Parses a brace-delimited scope as a linear sequence of statements.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Preserves an empty block and restores all names declared within a nested block.
 * @param new_scope False when a function body shares the parameter scope.
 * @return Compound statement with statements in lexical order.
 */
IrAggregate* ParserState::ParseCompoundStatement(bool new_scope) {
    using K        = LexTokenKind;
    auto* marker   = new_scope ? PushScope() : nullptr;
    auto* compound = Aggregate(
        Require(K::LEFT_BRACE), IrSyntaxKind::COMPOUND_STATEMENT, IrOperatorKind::EOpScope);
    while (Kind() != K::RIGHT_BRACE) {
        if (Kind() == K::END_OF_INPUT) {
            Fail("Unclosed compound statement", K::RIGHT_BRACE);
        }

        Attach(*compound, ParseStatement());
    }

    Require(K::RIGHT_BRACE);
    if (new_scope) {
        RestoreScope(marker);
    }

    Finish(*compound);
    return compound;
}

}
