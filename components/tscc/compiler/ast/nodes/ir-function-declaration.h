/**
 * @file ir-function-declaration.h
 * @brief Generated FunctionDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_FUNCTION_DECLARATION_H
#define TSCC_AST_NODES_IR_FUNCTION_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Binds a named callable with parameters, result type and optional implementation.
 */
class FunctionDeclaration final : public SyntaxNode<Kind::FUNCTION_DECLARATION> {
public:

    using SyntaxNode<Kind::FUNCTION_DECLARATION>::SyntaxNode;
};

}

#endif
