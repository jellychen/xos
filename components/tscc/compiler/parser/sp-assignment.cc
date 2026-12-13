/**
 * @file sp-assignment.cc
 * @brief Assignment recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Assignment production.
 * @code
 * <Assignment> ::= <BinaryExpression> <ConditionalExpression> <AssignmentTail>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Assignment() {
    auto* expression = BinaryExpression(4);
    if (expression->kind_ == K::ARROW_FUNCTION) {
        return expression;
    }
    return AssignmentTail(ConditionalExpression(expression));
}

}
