/**
 * @file ir-import-clause.h
 * @brief Generated ImportClause production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_IMPORT_CLAUSE_H
#define TSCC_AST_NODES_IR_IMPORT_CLAUSE_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Describes the default, namespace or named bindings of an import.
 */
class ImportClause final : public SyntaxNode<Kind::IMPORT_CLAUSE> {
public:

    using SyntaxNode<Kind::IMPORT_CLAUSE>::SyntaxNode;
};

}

#endif
