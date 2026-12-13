/**
 * @file sp-interface-declaration.cc
 * @brief InterfaceDeclaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Modifiers are already attached. The cursor points at the declaration keyword.
 * @code
 * <InterfaceDeclaration> ::= <Modifiers> "interface" <Identifier> <TypeParameters> <Heritage>
 *       <TypeLiteral>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::InterfaceDeclaration(Node* node) {
    arena_.Resolve(node, K::INTERFACE_DECLARATION);
    ++index_;
    Add(node, Name());
    TypeParameters(node);
    Heritage(node);
    Members(node);
    return Finish(node);
}

}
