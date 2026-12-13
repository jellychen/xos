/**
 * @file ir-jsdoc-link-plain.h
 * @brief Generated JSDocLinkPlain production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_LINK_PLAIN_H
#define TSCC_AST_NODES_IR_JSDOC_LINK_PLAIN_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Displays a documentation link as plain text.
 */
class JSDocLinkPlain final : public SyntaxNode<Kind::JSDOC_LINK_PLAIN> {
public:

    using SyntaxNode<Kind::JSDOC_LINK_PLAIN>::SyntaxNode;
};

}

#endif
