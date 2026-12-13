/**
 * @file ir-catch-clause.h
 * @brief Generated CatchClause production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_CATCH_CLAUSE_H
#define TSCC_AST_NODES_IR_CATCH_CLAUSE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Optionally binds a thrown value before running the handler.
 */
class CatchClause final : public SyntaxNode<Kind::CATCH_CLAUSE> {
public:

    using SyntaxNode<Kind::CATCH_CLAUSE>::SyntaxNode;
};

}

#endif
