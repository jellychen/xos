/**
 * @file sp-tuple-members.cc
 * @brief TupleMembers recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TupleMembers production.
 * @code
 * <TupleMembers> ::= <TupleMember>
 *     | <TupleMember> "," <TupleMembers>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::TupleMembers(Node* node) {
    while (!At(K::CLOSE_BRACKET_TOKEN) && !At(K::END_OF_FILE)) {
        Add(node, TupleMember());
        if (!Take(K::COMMA_TOKEN)) {
            break;
        }
    }
}

}
