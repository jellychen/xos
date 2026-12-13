/**
 * @file ir-heritage-clause.h
 * @brief Generated HeritageClause production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_HERITAGE_CLAUSE_H
#define TSCC_AST_NODES_IR_HERITAGE_CLAUSE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Records base types or implemented contracts in declaration order.
 */
class HeritageClause final : public SyntaxNode<Kind::HERITAGE_CLAUSE> {
public:

    using SyntaxNode<Kind::HERITAGE_CLAUSE>::SyntaxNode;
};

}

#endif
