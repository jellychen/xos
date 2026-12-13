/**
 * @file sp-tagged-template-expression.cc
 * @brief TaggedTemplateExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TaggedTemplateExpression production.
 * @code
 * <TaggedTemplateExpression> ::= <TemplateExpression>
 *     | <NoSubstitutionTemplateLiteral>
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::TaggedTemplateExpression(Node* left) {
    auto* node = Chain(K::TAGGED_TEMPLATE_EXPRESSION, left);
    TypeArguments(node);
    Add(node, At(K::TEMPLATE_HEAD) ? TemplateExpression(true) : Leaf());
    return Finish(node);
}

}
