/**
 * @file ir-jsdoc.h
 * @brief Generated JSDoc production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_H
#define TSCC_AST_NODES_IR_JSDOC_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Groups a documentation comment with the tags that describe its declaration.
 */
class JSDoc final : public SyntaxNode<Kind::JSDOC> {
public:

    using SyntaxNode<Kind::JSDOC>::SyntaxNode;
};

}

#endif
