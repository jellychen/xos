/**
 * @file ir-jsdoc-throws-tag.h
 * @brief Generated JSDocThrowsTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_THROWS_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_THROWS_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Describes an exception that a function may throw.
 */
class JSDocThrowsTag final : public SyntaxNode<Kind::JSDOC_THROWS_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_THROWS_TAG>::SyntaxNode;
};

}

#endif
