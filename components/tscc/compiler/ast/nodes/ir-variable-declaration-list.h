/**
 * @file ir-variable-declaration-list.h
 * @brief Generated VariableDeclarationList production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_VARIABLE_DECLARATION_LIST_H
#define TSCC_AST_NODES_IR_VARIABLE_DECLARATION_LIST_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Shares binding and disposal rules across comma-separated declarations.
 */
class VariableDeclarationList final : public SyntaxNode<Kind::VARIABLE_DECLARATION_LIST> {
public:

    using SyntaxNode<Kind::VARIABLE_DECLARATION_LIST>::SyntaxNode;
};

}

#endif
