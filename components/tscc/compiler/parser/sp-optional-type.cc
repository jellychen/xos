/**
 * @file sp-optional-type.cc
 * @brief OptionalType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the OptionalType production.
 * @code
 * <OptionalType> ::= <Type> "?"
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::OptionalType(Node* left) {
    auto* node = Wrap(K::OPTIONAL_TYPE, left);
    ++index_;
    return Finish(node);
}

}
