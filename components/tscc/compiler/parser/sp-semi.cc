/**
 * @file sp-semi.cc
 * @brief Explicit and automatic semicolon termination.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Accept explicit or automatic semicolon termination.
 * @code
 * <Semi> ::= ";"
 *     | <AutomaticSemicolon>
 * @endcode
 */
void Parser::Semi() {
    if (!Take(K::SEMICOLON_TOKEN) && !At(K::END_OF_FILE) && !At(K::CLOSE_BRACE_TOKEN) &&
        !Peek().newline_ && !At(K::UNKNOWN)) {
        Error(1005);
    }
}

}
