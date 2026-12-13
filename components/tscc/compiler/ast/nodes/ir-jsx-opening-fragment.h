/**
 * @file ir-jsx-opening-fragment.h
 * @brief Generated JsxOpeningFragment production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSX_OPENING_FRAGMENT_H
#define TSCC_AST_NODES_IR_JSX_OPENING_FRAGMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Starts an unnamed JSX fragment.
 */
class JsxOpeningFragment final : public SyntaxNode<Kind::JSX_OPENING_FRAGMENT> {
public:

    using SyntaxNode<Kind::JSX_OPENING_FRAGMENT>::SyntaxNode;
};

}

#endif
