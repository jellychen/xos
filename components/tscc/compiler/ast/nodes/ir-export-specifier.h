/**
 * @file ir-export-specifier.h
 * @brief Generated ExportSpecifier production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_EXPORT_SPECIFIER_H
#define TSCC_AST_NODES_IR_EXPORT_SPECIFIER_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Publishes a binding with an optional external alias.
 */
class ExportSpecifier final : public SyntaxNode<Kind::EXPORT_SPECIFIER> {
public:

    using SyntaxNode<Kind::EXPORT_SPECIFIER>::SyntaxNode;
};

}

#endif
