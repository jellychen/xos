/**
 * @file ir-jsdoc-protected-tag.h
 * @brief Generated JSDocProtectedTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_PROTECTED_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_PROTECTED_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Allows documented access in the containing class and its subclasses.
 */
class JSDocProtectedTag final : public SyntaxNode<Kind::JSDOC_PROTECTED_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_PROTECTED_TAG>::SyntaxNode;
};

}

#endif
