/**
 * @file ir-jsdoc-optional-type.h
 * @brief Generated JSDocOptionalType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_OPTIONAL_TYPE_H
#define TSCC_AST_NODES_IR_JSDOC_OPTIONAL_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Allows an omitted argument in a documented signature.
 */
class JSDocOptionalType final : public SyntaxNode<Kind::JSDOC_OPTIONAL_TYPE> {
public:

    using SyntaxNode<Kind::JSDOC_OPTIONAL_TYPE>::SyntaxNode;
};

}

#endif
