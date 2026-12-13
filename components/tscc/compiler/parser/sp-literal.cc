/**
 * @file sp-literal.cc
 * @brief Literal recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Literal production.
 * @code
 * <Literal> ::= <NumericLiteral>
 *     | <StringLiteral>
 *     | <BigIntLiteral>
 *     | <RegularExpressionLiteral>
 *     | <NoSubstitutionTemplateLiteral>
 *     | "true"
 *     | "false"
 *     | "null"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Literal() {
    const auto& token = Peek();
    auto*       node  = Leaf();
    if (token.kind_ >= K::NO_SUBSTITUTION_TEMPLATE_LITERAL && token.kind_ <= K::TEMPLATE_TAIL) {
        const auto before = errors_.size();
        CheckEscapes(token);
        if (before != errors_.size()) {
            node->flags_ |= Flags::kNodeError;
        }
    }
    return node;
}

}
