/**
 * @file sp-binding.cc
 * @brief Binding recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Binding production.
 * @code
 * <Binding> ::= <Identifier>
 *     | <ObjectBindingPattern>
 *     | <ArrayBindingPattern>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Binding() {
    if (At(K::OPEN_BRACE_TOKEN)) {
        return ObjectBindingPattern();
    }
    if (At(K::OPEN_BRACKET_TOKEN)) {
        return ArrayBindingPattern();
    }
    if (Peek().kind_ >= K::BREAK_KEYWORD && Peek().kind_ < K::IMPLEMENTS_KEYWORD &&
        !At(K::THIS_KEYWORD)) {
        return Missing(1359);
    }
    return Name();
}

}
