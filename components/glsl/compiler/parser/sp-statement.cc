/**
 * @file sp-statement.cc
 * @brief Selects a statement production with bounded lookahead.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Dispatches structured control flow, blocks, declarations and expression statements.
 * @return One source statement.
 */
IrNode* ParserState::ParseStatement() {
    using K          = LexTokenKind;
    const auto depth = Enter();
    switch (Kind()) {
    case K::LEFT_BRACE: return ParseCompoundStatement();
    case K::KW_IF:      return ParseSelectionStatement();
    case K::KW_SWITCH:  return ParseSwitchStatement();
    case K::KW_FOR:
    case K::KW_WHILE:
    case K::KW_DO:      return ParseIterationStatement();
    case K::LEFT_BRACKET:
        if (NextKind() == K::LEFT_BRACKET) {
            return ParseAttributedStatement();
        }
        break;
    default:
        if (BranchOperator(Kind()) != IrOperatorKind::EOpNull) {
            return ParseJumpStatement();
        }
        break;
    }

    return StartsDeclaration() ? ParseDeclaration(false) : ParseExpressionStatement();
}

}
