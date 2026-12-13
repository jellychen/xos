/**
 * @file sp-tuple-member.cc
 * @brief TupleMember recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TupleMember production.
 * @code
 * <TupleMember> ::= <Type>
 *     | <OptionalType>
 *     | <RestType>
 *     | <NamedTupleMember>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::TupleMember() {
    if ((At(K::DOT_DOT_DOT_TOKEN) &&
         (Peek(2).kind_ == K::COLON_TOKEN ||
          (Peek(2).kind_ == K::QUESTION_TOKEN && Peek(3).kind_ == K::COLON_TOKEN))) ||
        Peek(1).kind_ == K::COLON_TOKEN ||
        (Peek(1).kind_ == K::QUESTION_TOKEN && Peek(2).kind_ == K::COLON_TOKEN)) {
        return NamedTupleMember();
    }
    if (At(K::DOT_DOT_DOT_TOKEN)) {
        return RestType();
    }

    auto* element = Type();
    return At(K::QUESTION_TOKEN) ? OptionalType(element) : element;
}

}
