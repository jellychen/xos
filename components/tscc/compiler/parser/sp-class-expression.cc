/**
 * @file sp-class-expression.cc
 * @brief ClassExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ClassExpression production.
 * @code
 * <ClassExpression> ::= "class" <OptionalLabel> <TypeParameters> <Heritage> "{" <Members> "}"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ClassExpression() {
    auto* node = Begin(K::CLASS_EXPRESSION);
    if (At(K::AT_TOKEN)) {
        Modifiers(node);
        if (!At(K::CLASS_KEYWORD)) {
            return MissingDeclaration(node, 1109);
        }
    }
    Expect(K::CLASS_KEYWORD);
    if (At(K::IDENTIFIER) ||
        (Peek().kind_ >= K::IMPLEMENTS_KEYWORD && !At(K::IMPLEMENTS_KEYWORD))) {
        Add(node, Name());
    }
    TypeParameters(node);
    Heritage(node);
    Members(node);
    return Finish(node);
}

}
