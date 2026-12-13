/**
 * @file sp-type-spans.cc
 * @brief TypeSpans recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TypeSpans production.
 * @code
 * <TypeSpans> ::= <TemplateLiteralTypeSpan>
 *     | <TemplateLiteralTypeSpan> <TypeSpans>
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::TypeSpans(Node* node) {
    while (!At(K::END_OF_FILE)) {
        const auto before = index_;
        Add(node, TemplateLiteralTypeSpan());
        if (index_ == before || tokens_[index_ - 1].kind_ != K::TEMPLATE_MIDDLE) {
            break;
        }
    }
}

}
