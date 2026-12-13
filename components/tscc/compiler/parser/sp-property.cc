/**
 * @file sp-property.cc
 * @brief Property recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Property production.
 * @code
 * <Property> ::= <PropertyAssignment>
 *     | <ShorthandPropertyAssignment>
 *     | <SpreadAssignment>
 *     | <MethodDeclaration>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Property() {
    if (At(K::DOT_DOT_DOT_TOKEN)) {
        return SpreadAssignment();
    }

    auto* node = Begin(K::SHORTHAND_PROPERTY_ASSIGNMENT);
    while (!At(K::ASYNC_KEYWORD) && Modifier() && !Peek(1).newline_ &&
           (Peek(1).kind_ >= K::IDENTIFIER || Peek(1).kind_ == K::OPEN_BRACKET_TOKEN)) {
        Add(node, Leaf());
    }
    if (Peek(1).kind_ >= K::IDENTIFIER || Peek(1).kind_ == K::OPEN_BRACKET_TOKEN ||
        Peek(1).kind_ == K::STRING_LITERAL || Peek(1).kind_ == K::NUMERIC_LITERAL) {
        if (At(K::GET_KEYWORD)) {
            return GetAccessor(node);
        }
        if (At(K::SET_KEYWORD)) {
            return SetAccessor(node);
        }
    }
    if (At(K::ASYNC_KEYWORD) && Modifier() && !Peek(1).newline_) {
        Add(node, Leaf());
    }
    const bool generator = At(K::ASTERISK_TOKEN);
    if (generator) {
        Add(node, Leaf());
    }
    const bool shorthand =
        At(K::IDENTIFIER) || (Peek().kind_ >= K::IMPLEMENTS_KEYWORD &&
                              !(At(K::AWAIT_KEYWORD) && (flags_ & Flags::kAwaitContext)) &&
                              !(At(K::YIELD_KEYWORD) && (flags_ & Flags::kYieldContext)));
    Add(node, Name());
    if (At(K::EXCLAMATION_TOKEN)) {
        Add(node, Leaf());
    } else {
        OptionalMark(node);
    }
    if (generator || At(K::OPEN_PAREN_TOKEN) || At(K::LESS_THAN_TOKEN)) {
        return MethodDeclaration(node);
    }
    if (!shorthand || At(K::COLON_TOKEN)) {
        return PropertyAssignment(node);
    }
    return ShorthandPropertyAssignment(node);
}

}
