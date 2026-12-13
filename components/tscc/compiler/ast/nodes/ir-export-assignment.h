/**
 * @file ir-export-assignment.h
 * @brief Generated ExportAssignment production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_EXPORT_ASSIGNMENT_H
#define TSCC_AST_NODES_IR_EXPORT_ASSIGNMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Exports the value of one expression as the module assignment or default.
 */
class ExportAssignment final : public SyntaxNode<Kind::EXPORT_ASSIGNMENT> {
public:

    using SyntaxNode<Kind::EXPORT_ASSIGNMENT>::SyntaxNode;
};

}

#endif
