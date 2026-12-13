/**
 * @file ir-array-binding-pattern.h
 * @brief Generated ArrayBindingPattern production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_ARRAY_BINDING_PATTERN_H
#define TSCC_AST_NODES_IR_ARRAY_BINDING_PATTERN_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Binds iterable elements by position, including holes and rest elements.
 */
class ArrayBindingPattern final : public SyntaxNode<Kind::ARRAY_BINDING_PATTERN> {
public:

    using SyntaxNode<Kind::ARRAY_BINDING_PATTERN>::SyntaxNode;
};

}

#endif
