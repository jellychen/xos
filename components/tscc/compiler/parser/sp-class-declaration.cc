/**
 * @file sp-class-declaration.cc
 * @brief ClassDeclaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Modifiers are already attached. The cursor points at the declaration keyword.
 * @code
 * <ClassDeclaration> ::= <Modifiers> "class" <Identifier> <TypeParameters> <Heritage> "{"
 *       <Members> "}"
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::ClassDeclaration(Node* node) {
    arena_.Resolve(node, K::CLASS_DECLARATION);
    ConsumeKeyword();
    if ((At(K::IDENTIFIER) || Peek().kind_ >= K::IMPLEMENTS_KEYWORD) &&
        (!At(K::IMPLEMENTS_KEYWORD) || Peek(1).kind_ == K::OPEN_BRACE_TOKEN) &&
        !At(K::LESS_THAN_TOKEN)) {
        Add(node, Name());
    }
    TypeParameters(node);

    /*
     * The exported class tail reserves await even when the name does not.
     */
    const auto outer = flags_;
    for (const auto* child : node->Children()) {
        if (child->kind_ == K::EXPORT_KEYWORD) {
            flags_ |= Flags::kAwaitContext;
            break;
        }
    }
    Heritage(node);
    Members(node);
    flags_ = outer;
    return Finish(node);
}

}
