/**
 * @file sp-template-literal-type-span.cc
 * @brief TemplateLiteralTypeSpan recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TemplateLiteralTypeSpan production.
 * @code
 * <TemplateLiteralTypeSpan> ::= <Type> <TemplateFragment>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::TemplateLiteralTypeSpan() {
    auto* node = Begin(K::TEMPLATE_LITERAL_TYPE_SPAN);
    Add(node, Type());
    TemplateFragment(node, false);
    return Finish(node);
}

}
