/**
 * @file ir-for-statement.h
 * @brief Generated ForStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_FOR_STATEMENT_H
#define TSCC_AST_NODES_IR_FOR_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Sequences initialization, condition, body and update with a loop scope.
 */
class ForStatement final : public SyntaxNode<Kind::FOR_STATEMENT> {
public:

    using SyntaxNode<Kind::FOR_STATEMENT>::SyntaxNode;
};

}

#endif
