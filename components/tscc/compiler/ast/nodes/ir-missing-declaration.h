/**
 * @file ir-missing-declaration.h
 * @brief Generated MissingDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_MISSING_DECLARATION_H
#define TSCC_AST_NODES_IR_MISSING_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Keeps a declaration position in the tree after a syntax error.
 */
class MissingDeclaration final : public SyntaxNode<Kind::MISSING_DECLARATION> {
public:

    using SyntaxNode<Kind::MISSING_DECLARATION>::SyntaxNode;
};

}

#endif
