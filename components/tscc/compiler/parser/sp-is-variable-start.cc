/**
 * @file sp-is-variable-start.cc
 * @brief IsVariableStart recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Check for a declaration list including await using.
 * @return True when the production matches.
 */
bool Parser::IsVariableStart() const {
    if (At(K::USING_KEYWORD)) {
        return !Peek(1).newline_ &&
               (Peek(1).kind_ >= K::IDENTIFIER || Peek(1).kind_ == K::OPEN_BRACE_TOKEN);
    }
    if (At(K::LET_KEYWORD)) {
        return Peek(1).kind_ >= K::IDENTIFIER || Peek(1).kind_ == K::OPEN_BRACE_TOKEN ||
               Peek(1).kind_ == K::OPEN_BRACKET_TOKEN;
    }
    return At(K::CONST_KEYWORD) || At(K::VAR_KEYWORD) ||
           (At(K::AWAIT_KEYWORD) && Peek(1).kind_ == K::USING_KEYWORD && !Peek(1).newline_ &&
            !Peek(2).newline_ &&
            (Peek(2).kind_ >= K::IDENTIFIER || Peek(2).kind_ == K::OPEN_BRACE_TOKEN));
}

}
