/**
 * @file sp-indexed-access-type.cc
 * @brief IndexedAccessType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The object type is complete. Consume one bracket suffix and wrap the given left operand.
 * @code
 * <IndexedAccessType> ::= "[" <Type> "]"
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::IndexedAccessType(Node* left) {
    auto* node = Wrap(K::INDEXED_ACCESS_TYPE, left);
    ++index_;
    Add(node, Type());
    Expect(K::CLOSE_BRACKET_TOKEN);
    return Finish(node);
}

}
