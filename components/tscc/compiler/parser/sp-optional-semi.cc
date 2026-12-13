/**
 * @file sp-optional-semi.cc
 * @brief OptionalSemi recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the OptionalSemi production.
 * @code
 * <OptionalSemi> ::= ";"
 *     | ε
 * @endcode
 */
void Parser::OptionalSemi() {
    Take(K::SEMICOLON_TOKEN);
}

}
