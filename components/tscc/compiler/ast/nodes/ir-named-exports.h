/**
 * @file ir-named-exports.h
 * @brief Generated NamedExports production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_NAMED_EXPORTS_H
#define TSCC_AST_NODES_IR_NAMED_EXPORTS_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Groups the named exports in a declaration.
 */
class NamedExports final : public SyntaxNode<Kind::NAMED_EXPORTS> {
public:

    using SyntaxNode<Kind::NAMED_EXPORTS>::SyntaxNode;
};

}

#endif
