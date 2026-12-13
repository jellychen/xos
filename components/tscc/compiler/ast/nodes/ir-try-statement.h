/**
 * @file ir-try-statement.h
 * @brief Generated TryStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_TRY_STATEMENT_H
#define TSCC_AST_NODES_IR_TRY_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Runs protected statements with optional exception handling and cleanup.
 */
class TryStatement final : public SyntaxNode<Kind::TRY_STATEMENT> {
public:

    using SyntaxNode<Kind::TRY_STATEMENT>::SyntaxNode;
};

}

#endif
