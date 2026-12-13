/**
 * @file sp-modifiers.cc
 * @brief Modifiers recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Read decorators and contextual modifiers until the declaration or member starts.
 * @code
 * <Modifiers> ::= <Modifier> <Modifiers>
 *     | <Decorator> <Modifiers>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Modifiers(Node* node) {
    bool hasStatic = false;
    while (!At(K::END_OF_FILE)) {
        if (At(K::AT_TOKEN)) {
            Add(node, Decorator());
        } else if (
            !node->Children().empty() && At(K::EXPORT_KEYWORD) &&
            (Peek(1).kind_ == K::AS_KEYWORD || Peek(1).kind_ == K::OPEN_BRACE_TOKEN ||
             Peek(1).kind_ == K::ASTERISK_TOKEN ||
             (Peek(1).kind_ == K::DEFAULT_KEYWORD && Peek(2).kind_ == K::IDENTIFIER))) {
            break;
        } else if (At(K::STATIC_KEYWORD) && (hasStatic || Peek(1).kind_ == K::OPEN_BRACE_TOKEN)) {
            break;
        } else if (Modifier()) {
            hasStatic |= At(K::STATIC_KEYWORD);
            Add(node, Leaf());
        } else {
            break;
        }
    }
}

}
