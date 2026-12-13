/**
 * @file ir-default-clause.h
 * @brief Generated DefaultClause production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_DEFAULT_CLAUSE_H
#define TSCC_AST_NODES_IR_DEFAULT_CLAUSE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Selects the fallback statements when no case matches.
 */
class DefaultClause final : public SyntaxNode<Kind::DEFAULT_CLAUSE> {
public:

    using SyntaxNode<Kind::DEFAULT_CLAUSE>::SyntaxNode;
};

}

#endif
