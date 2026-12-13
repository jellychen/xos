/**
 * @file sp-assignment-tail.cc
 * @brief AssignmentTail recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"
#include "sp-assignment-operator.h"

namespace XOS::TSCC {

/**
 * @brief The target is complete. Consume the assignment operator before descending on its right
 * operand.
 * @code
 * <AssignmentTail> ::= <AssignmentOperator> <Assignment>
 *     | ε
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::AssignmentTail(Node* left) {
    size_t     width        = 1;
    const auto operatorKind = BinaryOperator(width);
    if (!Detail::AssignmentOperator(operatorKind) || left->kind_ == K::BINARY_EXPRESSION ||
        left->kind_ == K::CONDITIONAL_EXPRESSION || left->kind_ == K::PREFIX_UNARY_EXPRESSION ||
        left->kind_ == K::AWAIT_EXPRESSION || left->kind_ == K::VOID_EXPRESSION ||
        left->kind_ == K::DELETE_EXPRESSION || left->kind_ == K::TYPE_OF_EXPRESSION ||
        left->kind_ == K::POSTFIX_UNARY_EXPRESSION || left->kind_ == K::ARROW_FUNCTION) {
        return left;
    }

    /*
     * Consume the assignment operator before entering the right-associative operand.
     */
    auto* node = Wrap(K::BINARY_EXPRESSION, left);
    Add(node, OperatorToken(operatorKind, width));
    Add(node, Assignment());
    return Finish(node);
}

}
