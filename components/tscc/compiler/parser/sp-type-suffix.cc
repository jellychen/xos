/**
 * @file sp-type-suffix.cc
 * @brief TypeSuffix recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TypeSuffix production.
 * @code
 * <TypeSuffix> ::= <ArrayType> <TypeSuffix>
 *     | <IndexedAccessType> <TypeSuffix>
 *     | ε
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::TypeSuffix(Node* left) {
    for (;;) {
        const auto before = index_;
        while (At(K::OPEN_BRACKET_TOKEN) && !Peek().newline_) {
            left =
                (Peek(1).kind_ == K::CLOSE_BRACKET_TOKEN || Peek(1).kind_ == K::PRIVATE_IDENTIFIER)
                    ? ArrayType(left)
                    : IndexedAccessType(left);
        }
        while (!Peek().newline_ &&
               (At(K::EXCLAMATION_TOKEN) ||
                (At(K::QUESTION_TOKEN) && !(flags_ & Flags::kDisallowConditionalTypesContext) &&
                 (Peek(1).kind_ == K::SEMICOLON_TOKEN || Peek(1).kind_ == K::EQUALS_TOKEN ||
                  Peek(1).kind_ == K::CLOSE_PAREN_TOKEN || Peek(1).kind_ == K::GREATER_THAN_TOKEN ||
                  Peek(1).kind_ == K::END_OF_FILE)))) {
            left = At(K::QUESTION_TOKEN) ? JSDocNullableType(left) : JSDocNonNullableType(left);
        }
        if (index_ == before || !(flags_ & Flags::kJsDoc)) {
            break;
        }
    }
    return left;
}

}
