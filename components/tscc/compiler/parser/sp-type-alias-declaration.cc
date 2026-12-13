/**
 * @file sp-type-alias-declaration.cc
 * @brief TypeAliasDeclaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Modifiers are already attached. The cursor points at the declaration keyword.
 * @code
 * <TypeAliasDeclaration> ::= <Modifiers> "type" <Identifier> <TypeParameters> "=" <Type> <Semi>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::TypeAliasDeclaration(Node* node) {
    arena_.Resolve(node, K::TYPE_ALIAS_DECLARATION);
    ConsumeKeyword();
    if (Peek().newline_) {
        Error(1142);
    }
    Add(node, Name());
    TypeParameters(node);
    Expect(K::EQUALS_TOKEN);
    Add(node, At(K::INTRINSIC_KEYWORD) && Peek(1).kind_ != K::DOT_TOKEN ? Leaf() : Type());
    Semi();
    return Finish(node);
}

}
