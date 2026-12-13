/**
 * @file ir-object-binding-pattern.h
 * @brief Generated ObjectBindingPattern production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_OBJECT_BINDING_PATTERN_H
#define TSCC_AST_NODES_IR_OBJECT_BINDING_PATTERN_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Extracts named properties into local bindings.
 */
class ObjectBindingPattern final : public SyntaxNode<Kind::OBJECT_BINDING_PATTERN> {
public:

    using SyntaxNode<Kind::OBJECT_BINDING_PATTERN>::SyntaxNode;
};

}

#endif
