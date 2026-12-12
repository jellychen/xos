/**
 * @file sp-expression.cc
 * @brief Recognizes expression as a left-associated list of assignment expressions.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Reads comma operators where the surrounding production allows them.
 * @param prefix Optional completed first postfix expression from declaration disambiguation.
 * @return Left-associated expression tree.
 */
IrTyped* ParserState::ParseExpression(IrTyped* prefix) {
    auto* left = ParseAssignment(prefix);
    while (Kind() == LexTokenKind::COMMA) {
        const auto op    = Take();
        auto*      right = ParseAssignment();
        left             = Binary(op, IrOperatorKind::EOpComma, *left, *right);
        left->type_      = right->type_;
    }

    return left;
}

}
