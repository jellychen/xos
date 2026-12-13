/**
 * @file ir-jsdoc-link.h
 * @brief Generated JSDocLink production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_LINK_H
#define TSCC_AST_NODES_IR_JSDOC_LINK_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Links to a symbol or URL from documentation prose.
 */
class JSDocLink final : public SyntaxNode<Kind::JSDOC_LINK> {
public:

    using SyntaxNode<Kind::JSDOC_LINK>::SyntaxNode;
};

}

#endif
