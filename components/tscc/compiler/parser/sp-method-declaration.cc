/**
 * @file sp-method-declaration.cc
 * @brief MethodDeclaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The name and optional marker are attached. Resume at the type parameters or opening
 * parenthesis.
 * @code
 * <MethodDeclaration> ::= <Modifiers> <Name> <Signature> <FunctionBody>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::MethodDeclaration(Node* node) {
    arena_.Resolve(node, K::METHOD_DECLARATION);
    MemberBody(node);
    return Finish(node);
}

}
