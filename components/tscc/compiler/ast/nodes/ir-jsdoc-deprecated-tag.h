/**
 * @file ir-jsdoc-deprecated-tag.h
 * @brief Generated JSDocDeprecatedTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_DEPRECATED_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_DEPRECATED_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Marks a declaration as deprecated for editor diagnostics.
 */
class JSDocDeprecatedTag final : public SyntaxNode<Kind::JSDOC_DEPRECATED_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_DEPRECATED_TAG>::SyntaxNode;
};

}

#endif
