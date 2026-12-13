/**
 * @file sp-shorthand-property-assignment.cc
 * @brief ShorthandPropertyAssignment recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The identifier is attached. Only a default initializer may follow.
 * @code
 * <ShorthandPropertyAssignment> ::= <Identifier>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::ShorthandPropertyAssignment(Node* node) {
    if (At(K::EQUALS_TOKEN)) {
        Add(node, Leaf());
        const auto outer = flags_;
        flags_ &= ~Flags::kDisallowIn;
        Add(node, Assignment());
        flags_ = outer;
    }
    return Finish(node);
}

}
