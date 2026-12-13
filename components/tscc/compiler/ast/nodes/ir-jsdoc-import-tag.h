/**
 * @file ir-jsdoc-import-tag.h
 * @brief Generated JSDocImportTag production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_JSDOC_IMPORT_TAG_H
#define TSCC_AST_NODES_IR_JSDOC_IMPORT_TAG_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Makes a type from another module available in documentation.
 */
class JSDocImportTag final : public SyntaxNode<Kind::JSDOC_IMPORT_TAG> {
public:

    using SyntaxNode<Kind::JSDOC_IMPORT_TAG>::SyntaxNode;
};

}

#endif
