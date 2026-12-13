/**
 * @file ir-method-declaration.h
 * @brief Generated MethodDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_METHOD_DECLARATION_H
#define TSCC_AST_NODES_IR_METHOD_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Defines a named method with its own parameter scope and body.
 */
class MethodDeclaration final : public SyntaxNode<Kind::METHOD_DECLARATION> {
public:

    using SyntaxNode<Kind::METHOD_DECLARATION>::SyntaxNode;
};

}

#endif
