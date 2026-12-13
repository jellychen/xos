/**
 * @file ir-arrow-function.h
 * @brief Generated ArrowFunction production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_ARROW_FUNCTION_H
#define TSCC_AST_NODES_IR_ARROW_FUNCTION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Captures the lexical receiver and returns either an expression or a block result.
 */
class ArrowFunction final : public SyntaxNode<Kind::ARROW_FUNCTION> {
public:

    using SyntaxNode<Kind::ARROW_FUNCTION>::SyntaxNode;
};

}

#endif
