/**
 * @file ir-jsdoc-satisfies-tag.h
 * @brief Generated JSDocSatisfiesTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_SATISFIES_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_SATISFIES_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Checks a documented value against a type while preserving inference.
 */
class JSDocSatisfiesTag final : public SyntaxNode<Kind::JSDOC_SATISFIES_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_SATISFIES_TAG>::SyntaxNode;
};

}

#endif
