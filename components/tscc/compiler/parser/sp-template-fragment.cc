/**
 * @file sp-template-fragment.cc
 * @brief TemplateFragment recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TemplateFragment production.
 * @code
 * <TemplateFragment> ::= <TemplateMiddle>
 *     | <TemplateTail>
 * @endcode
 * @param tagged True when the tag receives raw escape sequences.
 * @param node Owner of the children in source order.
 */
void Parser::TemplateFragment(Node* node, bool tagged) {
    if (At(K::TEMPLATE_MIDDLE) || At(K::TEMPLATE_TAIL)) {
        Add(node, tagged ? Leaf() : Literal());
    } else {
        Error(1005);
        Add(node, Finish(Begin(K::TEMPLATE_TAIL)));
    }
}

}
