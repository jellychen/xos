/**
 * @file ir-empty-statement.h
 * @brief Generated EmptyStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_EMPTY_STATEMENT_H
#define TSCC_AST_NODES_IR_EMPTY_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Occupies a statement position without evaluating an expression.
 */
class EmptyStatement final : public SyntaxNode<Kind::EMPTY_STATEMENT> {
public:

    using SyntaxNode<Kind::EMPTY_STATEMENT>::SyntaxNode;
};

}

#endif
