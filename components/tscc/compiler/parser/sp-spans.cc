/**
 * @file sp-spans.cc
 * @brief Spans recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Spans production.
 * @code
 * <Spans> ::= <TemplateSpan>
 *     | <TemplateSpan> <Spans>
 * @endcode
 * @param tagged True when the tag receives raw escape sequences.
 * @param node Owner of the children in source order.
 */
void Parser::Spans(Node* node, bool tagged) {
    for (;;) {
        const auto before = index_;
        Add(node, TemplateSpan(tagged));
        if (index_ == before || tokens_[index_ - 1].kind_ != K::TEMPLATE_MIDDLE) {
            break;
        }
    }
}

}
