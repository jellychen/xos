/**
 * @file ir-import-equals-declaration.h
 * @brief Generated ImportEqualsDeclaration production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_IMPORT_EQUALS_DECLARATION_H
#define TSCC_AST_NODES_IR_IMPORT_EQUALS_DECLARATION_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Binds a local alias to a module reference.
 */
class ImportEqualsDeclaration final : public SyntaxNode<Kind::IMPORT_EQUALS_DECLARATION> {
public:

    using SyntaxNode<Kind::IMPORT_EQUALS_DECLARATION>::SyntaxNode;
};

}

#endif
