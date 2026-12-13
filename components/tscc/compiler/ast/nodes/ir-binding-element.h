/**
 * @file ir-binding-element.h
 * @brief Generated BindingElement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_BINDING_ELEMENT_H
#define TSCC_AST_NODES_IR_BINDING_ELEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Selects a value from a destructured source and applies an optional default.
 */
class BindingElement final : public SyntaxNode<Kind::BINDING_ELEMENT> {
public:

    using SyntaxNode<Kind::BINDING_ELEMENT>::SyntaxNode;
};

}

#endif
