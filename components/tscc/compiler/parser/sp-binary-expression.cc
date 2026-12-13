/**
 * @file sp-binary-expression.cc
 * @brief BinaryExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The binding power limits the binary tail. Tighter operations become nested right
 * operands.
 * @code
 * <BinaryExpression> ::= <UnaryOperand> <BinaryTail>
 * @endcode
 * @param minimum Minimum operator binding power.
 * @return Arena-owned subtree.
 */
Node* Parser::BinaryExpression(int minimum) {
    return BinaryTail(UnaryOperand(), minimum);
}

}
