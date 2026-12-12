/**
 * @file sp-iteration-statement.cc
 * @brief Parses while, do-while and for with separate condition, body and terminal roles.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Keeps for-initialization outside the loop node and inside the loop's lexical scope.
 * @return Loop, or a for-statement aggregate containing initialization and loop.
 */
IrNode* ParserState::ParseIterationStatement() {
    using K                = LexTokenKind;
    const auto keyword     = Take();
    auto*      scope       = PushScope();
    IrNode*    initializer = nullptr;
    IrNode*    body        = nullptr;
    IrTyped*   condition   = nullptr;
    IrTyped*   terminal    = nullptr;
    ++loops_;
    const bool is_do_while         = keyword.Kind() == K::KW_DO;
    const bool restore_before_test = is_do_while && standard_do_while_scope_;
    if (is_do_while) {
        body = ParseStatement();
        // Khronos ends the body scope before the test. glslang 16.0.0 pops it after the test.
        if (restore_before_test) {
            RestoreScope(scope);
        }
        Require(K::KW_WHILE);
        Require(K::LEFT_PAREN);
        condition = ParseExpression();
        Require(K::RIGHT_PAREN);
        Require(K::SEMICOLON);
    } else {
        Require(K::LEFT_PAREN);
        if (keyword.Kind() == K::KW_FOR) {
            initializer = StartsDeclaration() ? static_cast<IrNode*>(ParseDeclaration(false))
                                              : ParseExpressionStatement();
            if (Kind() != K::SEMICOLON) {
                condition = ParseCondition();
            }

            Require(K::SEMICOLON);
            if (Kind() != K::RIGHT_PAREN) {
                terminal = ParseExpression();
            }
        } else {
            condition = ParseCondition();
        }

        Require(K::RIGHT_PAREN);
        /*
         * A loop header and the outermost statements of its body share a scope.
         * A nested compound statement still establishes an independent scope.
         */
        body = Kind() == K::LEFT_BRACE ? ParseCompoundStatement(false) : ParseStatement();
    }

    if (!restore_before_test) {
        RestoreScope(scope);
    }

    --loops_;
    auto* loop = arena_.Make<IrLoop>(!is_do_while);
    Locate(*loop, keyword);
    Finish(*loop);
    Attach(*loop, condition, IrChildRole::CONDITION);
    Attach(*loop, body, IrChildRole::BODY);
    Attach(*loop, terminal, IrChildRole::TERMINAL);
    if (keyword.Kind() != K::KW_FOR) {
        return loop;
    }

    auto* sequence = Aggregate(keyword, IrSyntaxKind::FOR_STATEMENT);
    Attach(*sequence, initializer);
    Attach(*sequence, loop);
    Finish(*sequence);
    return sequence;
}

}
