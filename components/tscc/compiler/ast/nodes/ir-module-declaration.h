/**
 * @file ir-module-declaration.h
 * @brief Generated ModuleDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_MODULE_DECLARATION_H
#define TSCC_AST_NODES_IR_MODULE_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Introduces a namespace or ambient module that scopes its declarations.
 */
class ModuleDeclaration final : public SyntaxNode<Kind::MODULE_DECLARATION> {
public:

    using SyntaxNode<Kind::MODULE_DECLARATION>::SyntaxNode;
};

}

#endif
