/**
 * @file ir-import-specifier.h
 * @brief Generated ImportSpecifier production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_IMPORT_SPECIFIER_H
#define TSCC_AST_NODES_IR_IMPORT_SPECIFIER_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Selects an exported name and its optional local alias.
 */
class ImportSpecifier final : public SyntaxNode<Kind::IMPORT_SPECIFIER> {
public:

    using SyntaxNode<Kind::IMPORT_SPECIFIER>::SyntaxNode;
};

}

#endif
