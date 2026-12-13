/**
 * @file sp-export-assignment.cc
 * @brief ExportAssignment recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ExportAssignment production.
 * @code
 * <ExportAssignment> ::= "export" "=" <Assignment> <Semi>
 *     | "export" "default" <Assignment> <Semi>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::ExportAssignment(Node* node) {
    arena_.Resolve(node, K::EXPORT_ASSIGNMENT);
    ++index_;
    if (!Take(K::DEFAULT_KEYWORD)) {
        Expect(K::EQUALS_TOKEN);
    }
    const auto outer = flags_;
    flags_ |= Flags::kAwaitContext;
    Add(node, Assignment());
    flags_ = outer;
    Semi();
    return Finish(node);
}

}
