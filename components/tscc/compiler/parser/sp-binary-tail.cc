/**
 * @file sp-binary-tail.cc
 * @brief BinaryTail recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"
#include "sp-power.h"
#include "sp-type-relation.h"

namespace XOS::TSCC {

/**
 * @brief Accept operators at or above the current binding power. Only power associates to the
 * right.
 * @code
 * <BinaryTail> ::= <BinaryOperator> <BinaryExpression>
 *     | <AsExpression> <BinaryTail>
 *     | <SatisfiesExpression> <BinaryTail>
 *     | ε
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @param minimum Minimum operator binding power.
 * @return Arena-owned subtree.
 */
Node* Parser::BinaryTail(Node* left, int minimum) {
    /*
     * Fold left-associative operators as siblings. Only tighter operators and
     * right-associative powers enter a nested operand parser.
     */
    int reduced = 0;
    while (!At(K::END_OF_FILE) && left->kind_ != K::ARROW_FUNCTION) {
        size_t     width        = 1;
        const auto operatorKind = BinaryOperator(width);
        const int  rank         = Precedence(operatorKind);
        if (reduced &&
            (left->kind_ == K::AS_EXPRESSION || left->kind_ == K::SATISFIES_EXPRESSION) &&
            rank > reduced) {
            break;
        }
        if (rank < minimum) {
            break;
        }

        if (Detail::TypeRelation(operatorKind)) {
            if (Peek().newline_) {
                break;
            }
            left = At(K::AS_KEYWORD) ? AsExpression(left) : SatisfiesExpression(left);
            continue;
        }

        if (operatorKind == K::ASTERISK_ASTERISK_TOKEN &&
            (left->kind_ == K::TYPE_ASSERTION_EXPRESSION || left->kind_ == K::VOID_EXPRESSION ||
             left->kind_ == K::DELETE_EXPRESSION || left->kind_ == K::TYPE_OF_EXPRESSION ||
             left->kind_ == K::AWAIT_EXPRESSION ||
             (left->kind_ == K::PREFIX_UNARY_EXPRESSION && left->text_.size() == 1))) {
            const int code = left->kind_ == K::TYPE_ASSERTION_EXPRESSION ? 17007 : 17006;
            errors_.push_back({code, left->start_, left->end_, left->first_});
            pending_error_ = true;
        }
        auto* node = Wrap(K::BINARY_EXPRESSION, left);
        Add(node, OperatorToken(operatorKind, width));
        if (At(K::OPEN_PAREN_TOKEN) && Peek(2).kind_ == K::COLON_TOKEN) {
            Add(node, BinaryTail(ExpressionSuffix(ParenthesizedExpression()), rank + 1));
        } else {
            Add(node, BinaryExpression(rank + (Detail::Power(operatorKind) ? 0 : 1)));
        }
        left    = Finish(node);
        reduced = rank;
    }
    return left;
}

}
