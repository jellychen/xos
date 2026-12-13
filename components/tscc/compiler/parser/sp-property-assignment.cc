/**
 * @file sp-property-assignment.cc
 * @brief PropertyAssignment recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The property name is attached. Consume the colon and its assignment expression.
 * @code
 * <PropertyAssignment> ::= <Name> ":" <Assignment>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::PropertyAssignment(Node* node) {
    arena_.Resolve(node, K::PROPERTY_ASSIGNMENT);
    Expect(K::COLON_TOKEN);
    const auto outer = flags_;
    flags_ &= ~Flags::kDisallowIn;
    Add(node, Assignment());
    flags_ = outer;
    return Finish(node);
}

}
