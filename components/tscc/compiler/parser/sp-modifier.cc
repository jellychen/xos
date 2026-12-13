/**
 * @file sp-modifier.cc
 * @brief Modifier recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Modifier production.
 * @code
 * <Modifier> ::= "export"
 *     | "abstract"
 *     | "private"
 *     | "protected"
 *     | "public"
 *     | "readonly"
 *     | "default"
 *     | "async"
 *     | "static"
 *     | "declare"
 *     | "accessor"
 *     | "override"
 *     | "const"
 * @endcode
 * @return True when the production matches.
 */
bool Parser::Modifier() const {
    /*
     * A contextual keyword immediately before punctuation is itself the name.
     */
    if (Peek(1).newline_ && !At(K::EXPORT_KEYWORD) && !At(K::DEFAULT_KEYWORD) &&
        !At(K::STATIC_KEYWORD)) {
        return false;
    }
    switch (Peek(1).kind_) {
    case K::END_OF_FILE:   return false;
    case K::AT_TOKEN:      return At(K::EXPORT_KEYWORD) || At(K::DEFAULT_KEYWORD);
    case K::TEMPLATE_HEAD:
    case K::NO_SUBSTITUTION_TEMPLATE_LITERAL:
    case K::GREATER_THAN_TOKEN:
    case K::LESS_THAN_TOKEN:                  return false;
    case K::INSTANCE_OF_KEYWORD:
        return At(K::PUBLIC_KEYWORD) || At(K::PRIVATE_KEYWORD) || At(K::PROTECTED_KEYWORD);
    case K::OPEN_PAREN_TOKEN:
    case K::DOT_TOKEN:
    case K::COLON_TOKEN:
    case K::EQUALS_TOKEN:
    case K::QUESTION_TOKEN:
    case K::COMMA_TOKEN:
    case K::CLOSE_PAREN_TOKEN:
    case K::CLOSE_BRACE_TOKEN:
    case K::SEMICOLON_TOKEN:   return false;
    default:                   break;
    }

    return (At(K::CONST_KEYWORD) && Peek(1).kind_ == K::ENUM_KEYWORD) || At(K::EXPORT_KEYWORD) ||
           At(K::DEFAULT_KEYWORD) || At(K::DECLARE_KEYWORD) || At(K::ABSTRACT_KEYWORD) ||
           At(K::READONLY_KEYWORD) || At(K::PUBLIC_KEYWORD) || At(K::PRIVATE_KEYWORD) ||
           At(K::PROTECTED_KEYWORD) || At(K::STATIC_KEYWORD) || At(K::OVERRIDE_KEYWORD) ||
           At(K::ACCESSOR_KEYWORD) ||
           (At(K::ASYNC_KEYWORD) && Peek(1).kind_ != K::OPEN_PAREN_TOKEN);
}

}
