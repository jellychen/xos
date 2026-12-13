/**
 * @file sp-variable-statement.cc
 * @brief VariableStatement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Modifiers are already attached. The cursor points at the declaration keyword.
 * @code
 * <VariableStatement> ::= <Modifiers> <VariableDeclarationList> <Semi>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::VariableStatement(Node* node) {
    arena_.Resolve(node, K::VARIABLE_STATEMENT);
    Add(node, VariableDeclarationList());
    Semi();
    return Finish(node);
}

}
