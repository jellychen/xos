/**
 * @file sp-template-expression.cc
 * @brief TemplateExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TemplateExpression production.
 * @code
 * <TemplateExpression> ::= <TemplateHead> <Spans>
 * @endcode
 * @param tagged True when the tag receives raw escape sequences.
 * @return Arena-owned subtree.
 */
Node* Parser::TemplateExpression(bool tagged) {
    auto* node = Begin(K::TEMPLATE_EXPRESSION);
    Add(node, tagged ? Leaf() : Literal());
    Spans(node, tagged);
    return Finish(node);
}

}
