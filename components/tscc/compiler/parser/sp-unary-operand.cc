/**
 * @file sp-unary-operand.cc
 * @brief Primary operands with postfix continuations.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Read a primary followed by its access, call and postfix suffixes.
 * @code
 * <UnaryOperand> ::= <Primary> <ExpressionSuffix>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::UnaryOperand() {
    return ExpressionSuffix(Primary());
}

}
