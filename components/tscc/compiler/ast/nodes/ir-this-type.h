/**
 * @file ir-this-type.h
 * @brief Generated ThisType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_THIS_TYPE_H
#define TSCC_AST_NODES_IR_THIS_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Refers to the polymorphic receiver type in a member declaration.
 */
class ThisType final : public SyntaxNode<Kind::THIS_TYPE> {
public:

    using SyntaxNode<Kind::THIS_TYPE>::SyntaxNode;
};

}

#endif
