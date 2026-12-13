/**
 * @file ir-constructor.h
 * @brief Generated Constructor production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_CONSTRUCTOR_H
#define TSCC_AST_NODES_IR_CONSTRUCTOR_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Initializes instances and may introduce parameter properties.
 */
class Constructor final : public SyntaxNode<Kind::CONSTRUCTOR> {
public:

    using SyntaxNode<Kind::CONSTRUCTOR>::SyntaxNode;
};

}

#endif
