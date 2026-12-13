/**
 * @file ir-jsdoc-implements-tag.h
 * @brief Generated JSDocImplementsTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_IMPLEMENTS_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_IMPLEMENTS_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Lists a contract implemented by a documented class.
 */
class JSDocImplementsTag final : public SyntaxNode<Kind::JSDOC_IMPLEMENTS_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_IMPLEMENTS_TAG>::SyntaxNode;
};

}

#endif
