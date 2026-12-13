/**
 * @file ir-case-clause.h
 * @brief Generated CaseClause production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_CASE_CLAUSE_H
#define TSCC_AST_NODES_IR_CASE_CLAUSE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Supplies a comparison expression and the statements reached on a match.
 */
class CaseClause final : public SyntaxNode<Kind::CASE_CLAUSE> {
public:

    using SyntaxNode<Kind::CASE_CLAUSE>::SyntaxNode;

    /**
     * @brief Inspect the test child of this production.
     * @return Borrowed child or null when omitted or missing during recovery.
     */
    [[nodiscard]] const Node* Test() const noexcept {
        return Child(0);
    }
};

}

#endif
