/**
 * @file sp-conditional-expression.cc
 * @brief ConditionalExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The condition is complete. An absent question mark leaves the original node intact.
 * @code
 * <ConditionalExpression> ::= "?" <Assignment> ":" <Assignment>
 *     | ε
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::ConditionalExpression(Node* left) {
    if (!At(K::QUESTION_TOKEN)) {
        return left;
    }

    auto* node = Wrap(K::CONDITIONAL_EXPRESSION, left);
    Add(node, Leaf());
    const auto outer       = flags_;
    const bool conditional = conditional_operand_;
    conditional_operand_   = true;
    flags_ &= ~Flags::kDisallowIn;
    Add(node, Assignment());
    flags_               = outer;
    conditional_operand_ = conditional;
    if (At(K::COLON_TOKEN)) {
        Add(node, Leaf());
    } else {
        Error(1005);
        Add(node, Finish(Begin(K::COLON_TOKEN)));
        Add(node, Finish(Begin(K::IDENTIFIER)));
        return Finish(node);
    }
    Add(node, Assignment());
    return Finish(node);
}

}
