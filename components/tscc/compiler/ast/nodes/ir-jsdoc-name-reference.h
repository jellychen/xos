/**
 * @file ir-jsdoc-name-reference.h
 * @brief Generated JSDocNameReference production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_NAME_REFERENCE_H
#define TSCC_AST_NODES_IR_JSDOC_NAME_REFERENCE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Names a declaration referenced by a documentation tag.
 */
class JSDocNameReference final : public SyntaxNode<Kind::JSDOC_NAME_REFERENCE> {
public:

    using SyntaxNode<Kind::JSDOC_NAME_REFERENCE>::SyntaxNode;
};

}

#endif
