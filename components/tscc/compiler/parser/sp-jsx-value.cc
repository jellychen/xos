/**
 * @file sp-jsx-value.cc
 * @brief JsxValue recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the JsxValue production.
 * @code
 * <JsxValue> ::= <StringLiteral>
 *     | <JsxExpression>
 *     | <Jsx>
 * @endcode
 * @return Arena-owned subtree or null for a missing initializer.
 */
Node* Parser::JsxValue() {
    if (At(K::OPEN_BRACE_TOKEN)) {
        if (Peek(1).kind_ == K::DOT_DOT_DOT_TOKEN) {
            auto* expression = Begin(K::JSX_EXPRESSION);
            ++index_;
            Add(expression, Missing(1109));
            Expect(K::CLOSE_BRACE_TOKEN);
            return Finish(expression);
        }
        return JsxExpression();
    }
    if (At(K::LESS_THAN_TOKEN)) {
        return JsxRoots(Peek());
    }
    if (At(K::STRING_LITERAL)) {
        return Leaf();
    }
    Error(1145);
    return nullptr;
}

}
