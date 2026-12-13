/**
 * @file ir-jsdoc-nullable-type.h
 * @brief Generated JSDocNullableType production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_NULLABLE_TYPE_H
#define TSCC_AST_NODES_IR_JSDOC_NULLABLE_TYPE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Adds null to the annotated type.
 */
class JSDocNullableType final : public SyntaxNode<Kind::JSDOC_NULLABLE_TYPE> {
public:

    using SyntaxNode<Kind::JSDOC_NULLABLE_TYPE>::SyntaxNode;
};

}

#endif
