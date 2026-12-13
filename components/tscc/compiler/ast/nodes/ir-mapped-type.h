/**
 * @file ir-mapped-type.h
 * @brief Generated MappedType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_MAPPED_TYPE_H
#define TSCC_AST_NODES_IR_MAPPED_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Projects keys into a new object shape with per-key value types.
 */
class MappedType final : public SyntaxNode<Kind::MAPPED_TYPE> {
public:

    using SyntaxNode<Kind::MAPPED_TYPE>::SyntaxNode;
};

}

#endif
