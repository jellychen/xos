/**
 * @file ir-jsx-closing-fragment.h
 * @brief Generated JsxClosingFragment production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSX_CLOSING_FRAGMENT_H
#define TSCC_AST_NODES_IR_JSX_CLOSING_FRAGMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Ends an unnamed JSX fragment.
 */
class JsxClosingFragment final : public SyntaxNode<Kind::JSX_CLOSING_FRAGMENT> {
public:

    using SyntaxNode<Kind::JSX_CLOSING_FRAGMENT>::SyntaxNode;
};

}

#endif
