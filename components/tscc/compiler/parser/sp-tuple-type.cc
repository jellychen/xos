/**
 * @file sp-tuple-type.cc
 * @brief TupleType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TupleType production.
 * @code
 * <TupleType> ::= "[" <TupleMembers> "]"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::TupleType() {
    auto* node = Begin(K::TUPLE_TYPE);
    ++index_;
    TupleMembers(node);
    Expect(K::CLOSE_BRACKET_TOKEN);
    return Finish(node);
}

}
