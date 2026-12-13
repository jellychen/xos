/**
 * @file ir-jsx-attributes.h
 * @brief Generated JsxAttributes production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSX_ATTRIBUTES_H
#define TSCC_AST_NODES_IR_JSX_ATTRIBUTES_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Preserves attribute order so later values can override earlier ones.
 */
class JsxAttributes final : public SyntaxNode<Kind::JSX_ATTRIBUTES> {
public:

    using SyntaxNode<Kind::JSX_ATTRIBUTES>::SyntaxNode;
};

}

#endif
