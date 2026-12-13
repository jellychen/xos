/**
 * @file sp-result-type.cc
 * @brief Restrict identifier predicates to signature results.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Parse a return type with contextual predicate lookahead.
 * @code
 * <ResultType> ::= <TypePredicate>
 *     | <Type>
 * @endcode
 * @return Arena-owned return type or predicate.
 */
Node* Parser::ResultType() {
    if (Peek().kind_ >= K::IDENTIFIER && Peek(1).kind_ == K::IS_KEYWORD && !Peek(1).newline_) {
        return TypePredicate();
    }
    return Type();
}

}
