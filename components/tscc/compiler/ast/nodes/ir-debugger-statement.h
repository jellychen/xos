/**
 * @file ir-debugger-statement.h
 * @brief Generated DebuggerStatement production from typescript.bnf.
 */

#ifndef TSCC_AST_NODES_IR_DEBUGGER_STATEMENT_H
#define TSCC_AST_NODES_IR_DEBUGGER_STATEMENT_H

#include "../ir-syntax-node.h"

namespace XOS::TSCC::IR {

/**
 * @brief Requests a debugger breakpoint when debugging is enabled.
 */
class DebuggerStatement final : public SyntaxNode<Kind::DEBUGGER_STATEMENT> {
public:

    using SyntaxNode<Kind::DEBUGGER_STATEMENT>::SyntaxNode;
};

}

#endif
