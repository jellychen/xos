/**
 * @file ir-not-emitted-statement.h
 * @brief Generated NotEmittedStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_NOT_EMITTED_STATEMENT_H
#define TSCC_AST_NODES_IR_NOT_EMITTED_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Preserves source associations for a statement omitted during emission.
 */
class NotEmittedStatement final : public SyntaxNode<Kind::NOT_EMITTED_STATEMENT> {
public:

    using SyntaxNode<Kind::NOT_EMITTED_STATEMENT>::SyntaxNode;
};

}

#endif
