/**
 * @file sp-name.cc
 * @brief Name recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Read a declaration or member name including contextual keywords.
 * @code
 * <Name> ::= <Identifier>
 *     | <BigIntLiteral>
 *     | <PrivateIdentifier>
 *     | <StringLiteral>
 *     | <NumericLiteral>
 *     | <ComputedPropertyName>
 * @endcode
 * @return Borrowed node owned by the program arena.
 */
Node* Parser::Name() {
    if (At(K::OPEN_BRACKET_TOKEN)) {
        return ComputedPropertyName();
    }

    if (Peek().kind_ == K::PRIVATE_IDENTIFIER || Peek().kind_ == K::STRING_LITERAL ||
        Peek().kind_ == K::NUMERIC_LITERAL || At(K::BIG_INT_LITERAL)) {
        return Leaf();
    }
    if (Peek().kind_ == K::IDENTIFIER || Peek().kind_ >= K::BREAK_KEYWORD) {
        return Leaf(K::IDENTIFIER);
    }
    return Missing(1003);
}

}
