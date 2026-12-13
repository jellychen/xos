/**
 * @file sp-template-span.cc
 * @brief TemplateSpan recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TemplateSpan production.
 * @code
 * <TemplateSpan> ::= <Expression> <TemplateFragment>
 * @endcode
 * @param tagged True when the tag receives raw escape sequences.
 * @return Arena-owned subtree.
 */
Node* Parser::TemplateSpan(bool tagged) {
    auto* node = Begin(K::TEMPLATE_SPAN);
    Add(node, Expression());
    TemplateFragment(node, tagged);
    return Finish(node);
}

}
