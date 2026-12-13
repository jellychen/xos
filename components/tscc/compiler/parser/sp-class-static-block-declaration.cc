/**
 * @file sp-class-static-block-declaration.cc
 * @brief ClassStaticBlockDeclaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ClassStaticBlockDeclaration production.
 * @code
 * <ClassStaticBlockDeclaration> ::= <Modifiers> "static" <Block>
 * @endcode
 * @param node Member with its decorators and modifiers.
 * @return Arena-owned subtree.
 */
Node* Parser::ClassStaticBlockDeclaration(Node* node) {
    arena_.Resolve(node, K::CLASS_STATIC_BLOCK_DECLARATION);
    ++index_;
    const auto outer = flags_;
    flags_ &= ~Flags::kYieldContext;
    flags_ |= Flags::kAwaitContext;
    Add(node, Block());
    flags_ = outer;
    return Finish(node);
}

}
