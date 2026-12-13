/**
 * @file ir-block.h
 * @brief Generated Block production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_BLOCK_H
#define TSCC_AST_NODES_IR_BLOCK_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Groups statements under a lexical scope and preserves their execution order.
 */
class Block final : public SyntaxNode<Kind::BLOCK> {
public:

    using SyntaxNode<Kind::BLOCK>::SyntaxNode;
};

}

#endif
