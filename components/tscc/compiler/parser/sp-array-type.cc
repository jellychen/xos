/**
 * @file sp-array-type.cc
 * @brief ArrayType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The object type is complete. Consume one bracket suffix and wrap the given left operand.
 * @code
 * <ArrayType> ::= "[" "]"
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::ArrayType(Node* left) {
    auto* node = Wrap(K::ARRAY_TYPE, left);
    ++index_;
    Expect(K::CLOSE_BRACKET_TOKEN);
    return Finish(node);
}

}
