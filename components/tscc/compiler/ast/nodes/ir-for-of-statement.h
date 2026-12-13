/**
 * @file ir-for-of-statement.h
 * @brief Generated ForOfStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_FOR_OF_STATEMENT_H
#define TSCC_AST_NODES_IR_FOR_OF_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Iterates values from the iterable, optionally awaiting each step.
 */
class ForOfStatement final : public SyntaxNode<Kind::FOR_OF_STATEMENT> {
public:

    using SyntaxNode<Kind::FOR_OF_STATEMENT>::SyntaxNode;
};

}

#endif
