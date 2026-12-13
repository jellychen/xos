/**
 * @file ir-syntax-list.h
 * @brief Generated SyntaxList production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_SYNTAX_LIST_H
#define TSCC_AST_NODES_IR_SYNTAX_LIST_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Groups syntactic siblings for tooling without adding a runtime scope.
 */
class SyntaxList final : public SyntaxNode<Kind::SYNTAX_LIST> {
public:

    using SyntaxNode<Kind::SYNTAX_LIST>::SyntaxNode;
};

}

#endif
