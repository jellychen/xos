/**
 * @file ir-case-block.h
 * @brief Generated CaseBlock production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_CASE_BLOCK_H
#define TSCC_AST_NODES_IR_CASE_BLOCK_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Preserves the ordered switch clauses so fallthrough remains observable.
 */
class CaseBlock final : public SyntaxNode<Kind::CASE_BLOCK> {
public:

    using SyntaxNode<Kind::CASE_BLOCK>::SyntaxNode;
};

}

#endif
