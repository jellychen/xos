/**
 * @file ir-constructor-type.h
 * @brief Generated ConstructorType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_CONSTRUCTOR_TYPE_H
#define TSCC_AST_NODES_IR_CONSTRUCTOR_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Describes the signature and produced instance type of a constructor.
 */
class ConstructorType final : public SyntaxNode<Kind::CONSTRUCTOR_TYPE> {
public:

    using SyntaxNode<Kind::CONSTRUCTOR_TYPE>::SyntaxNode;
};

}

#endif
