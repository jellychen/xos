/**
 * @file sp-jsx.cc
 * @brief Jsx recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Jsx production.
 * @code
 * <Jsx> ::= <JsxElement>
 *     | <JsxSelfClosingElement>
 *     | <JsxFragment>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Jsx() {
    if (Peek(1).kind_ == K::GREATER_THAN_TOKEN) {
        return JsxFragment();
    }

    auto* open = JsxOpeningElement();

    if (!At(K::GREATER_THAN_TOKEN)) {
        return JsxSelfClosingElement(open);
    }
    Expect(K::GREATER_THAN_TOKEN);
    return JsxElement(Finish(open));
}

}
