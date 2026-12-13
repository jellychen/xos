/**
 * @file sp-yield-expression.cc
 * @brief YieldExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the YieldExpression production.
 * @code
 * <YieldExpression> ::= "yield" <OptionalExpression>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::YieldExpression() {
    auto* node  = Begin(K::YIELD_EXPRESSION);
    node->text_ = Peek().text_;
    ConsumeKeyword();
    if ((ExpressionStart() || At(K::ASTERISK_TOKEN)) && !Peek().newline_ &&
        !At(K::SEMICOLON_TOKEN) && !At(K::CLOSE_BRACE_TOKEN) && !At(K::CLOSE_BRACKET_TOKEN) &&
        !At(K::CLOSE_PAREN_TOKEN) && !At(K::COMMA_TOKEN) && !At(K::COLON_TOKEN) &&
        !At(K::END_OF_FILE)) {
        if (At(K::ASTERISK_TOKEN)) {
            Add(node, Leaf());
        }
        Add(node, Assignment());
    }
    return Finish(node);
}

}
