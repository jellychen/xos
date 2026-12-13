/**
 * @file sp-function-declaration.cc
 * @brief FunctionDeclaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Modifiers are already attached. The cursor points at the declaration keyword.
 * @code
 * <FunctionDeclaration> ::= <Modifiers> "function" <Identifier> <Signature> <FunctionBody>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::FunctionDeclaration(Node* node) {
    arena_.Resolve(node, K::FUNCTION_DECLARATION);
    ++index_;
    Function(node);
    if (At(K::EQUALS_TOKEN) && index_ && tokens_[index_ - 1].kind_ == K::CLOSE_BRACE_TOKEN) {
        Error(2809);
        ++index_;
    }
    return Finish(node);
}

}
