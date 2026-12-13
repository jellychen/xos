/**
 * @file ir-jsdoc-unknown-tag.h
 * @brief Generated JSDocUnknownTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_UNKNOWN_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_UNKNOWN_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Preserves an unrecognized tag and its payload for downstream tools.
 */
class JSDocUnknownTag final : public SyntaxNode<Kind::JSDOC_UNKNOWN_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_UNKNOWN_TAG>::SyntaxNode;
};

}

#endif
