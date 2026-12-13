/**
 * @file sp-bases.cc
 * @brief Bases recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Bases production.
 * @code
 * <Bases> ::= <ExpressionWithTypeArguments>
 *     | <ExpressionWithTypeArguments> "," <Bases>
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Bases(Node* node) {
    if (At(K::IMPLEMENTS_KEYWORD) || At(K::EXTENDS_KEYWORD) ||
        (At(K::OPEN_BRACE_TOKEN) &&
         !Followed(K::OPEN_BRACE_TOKEN, K::CLOSE_BRACE_TOKEN, K::OPEN_BRACE_TOKEN) &&
         !Followed(K::OPEN_BRACE_TOKEN, K::CLOSE_BRACE_TOKEN, K::COMMA_TOKEN))) {
        return;
    }
    if (At(K::AWAIT_KEYWORD) && (flags_ & Flags::kAwaitContext)) {
        Error(1109);
        ++index_;
        if (At(K::LESS_THAN_TOKEN)) {
            Error(1109);
            ++index_;
        }
    }
    do {
        if (At(K::VOID_KEYWORD)) {
            Error(1109);
            break;
        }
        Add(node, ExpressionWithTypeArguments());
        while (At(K::UNKNOWN)) {
            CheckToken();
            pending_error_ = true;
            ++index_;
        }
        if (At(K::GREATER_THAN_TOKEN)) {
            Error(1005);
            ++index_;
        }
    } while (Take(K::COMMA_TOKEN) && !At(K::OPEN_BRACE_TOKEN) && !At(K::IMPLEMENTS_KEYWORD) &&
             !At(K::EXTENDS_KEYWORD));
}

}
