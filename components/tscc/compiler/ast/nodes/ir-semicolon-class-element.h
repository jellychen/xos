/**
 * @file ir-semicolon-class-element.h
 * @brief Generated SemicolonClassElement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_SEMICOLON_CLASS_ELEMENT_H
#define TSCC_AST_NODES_IR_SEMICOLON_CLASS_ELEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Retains an empty class member without adding a property.
 */
class SemicolonClassElement final : public SyntaxNode<Kind::SEMICOLON_CLASS_ELEMENT> {
public:

    using SyntaxNode<Kind::SEMICOLON_CLASS_ELEMENT>::SyntaxNode;
};

}

#endif
