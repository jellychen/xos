/**
 * @file ir-jsx-fragment.h
 * @brief Generated JsxFragment production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSX_FRAGMENT_H
#define TSCC_AST_NODES_IR_JSX_FRAGMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Groups sibling elements without adding a named wrapper.
 */
class JsxFragment final : public SyntaxNode<Kind::JSX_FRAGMENT> {
public:

    using SyntaxNode<Kind::JSX_FRAGMENT>::SyntaxNode;
};

}

#endif
