/**
 * @file ir-module-block.h
 * @brief Generated ModuleBlock production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_MODULE_BLOCK_H
#define TSCC_AST_NODES_IR_MODULE_BLOCK_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Contains module declarations and statements in source order.
 */
class ModuleBlock final : public SyntaxNode<Kind::MODULE_BLOCK> {
public:

    using SyntaxNode<Kind::MODULE_BLOCK>::SyntaxNode;
};

}

#endif
