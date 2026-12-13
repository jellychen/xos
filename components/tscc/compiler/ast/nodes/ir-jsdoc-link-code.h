/**
 * @file ir-jsdoc-link-code.h
 * @brief Generated JSDocLinkCode production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_LINK_CODE_H
#define TSCC_AST_NODES_IR_JSDOC_LINK_CODE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Displays a documentation link using code formatting.
 */
class JSDocLinkCode final : public SyntaxNode<Kind::JSDOC_LINK_CODE> {
public:

    using SyntaxNode<Kind::JSDOC_LINK_CODE>::SyntaxNode;
};

}

#endif
