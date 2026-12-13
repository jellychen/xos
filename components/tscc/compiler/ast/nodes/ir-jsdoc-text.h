/**
 * @file ir-jsdoc-text.h
 * @brief Generated JSDocText production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_TEXT_H
#define TSCC_AST_NODES_IR_JSDOC_TEXT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Keeps prose between structured documentation tags.
 */
class JSDocText final : public SyntaxNode<Kind::JSDOC_TEXT> {
public:

    using SyntaxNode<Kind::JSDOC_TEXT>::SyntaxNode;
};

}

#endif
