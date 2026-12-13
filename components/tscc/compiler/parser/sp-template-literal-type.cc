/**
 * @file sp-template-literal-type.cc
 * @brief TemplateLiteralType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TemplateLiteralType production.
 * @code
 * <TemplateLiteralType> ::= <TemplateHead> <TypeSpans>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::TemplateLiteralType() {
    auto* node = Begin(K::TEMPLATE_LITERAL_TYPE);
    Add(node, Leaf());
    TypeSpans(node);
    return Finish(node);
}

}
