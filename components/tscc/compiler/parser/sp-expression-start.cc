/**
 * @file sp-expression-start.cc
 * @brief Identify expression starts for list and statement recovery.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Include binary operators so a missing left operand can be synthesized.
 * @return True for a primary, prefix or recoverable binary expression.
 */
bool Parser::ExpressionStart() const {
    const auto kind = Peek().kind_;
    if (kind == K::IDENTIFIER || kind == K::PRIVATE_IDENTIFIER || kind >= K::IMPLEMENTS_KEYWORD ||
        (kind >= K::NUMERIC_LITERAL && kind <= K::TEMPLATE_HEAD)) {
        return true;
    }
    switch (kind) {
    case K::OPEN_PAREN_TOKEN:
    case K::OPEN_BRACKET_TOKEN:
    case K::OPEN_BRACE_TOKEN:
    case K::AT_TOKEN:
    case K::CLASS_KEYWORD:
    case K::FUNCTION_KEYWORD:
    case K::NEW_KEYWORD:
    case K::THIS_KEYWORD:
    case K::SUPER_KEYWORD:
    case K::TRUE_KEYWORD:
    case K::FALSE_KEYWORD:
    case K::NULL_KEYWORD:
    case K::DELETE_KEYWORD:
    case K::TYPE_OF_KEYWORD:
    case K::VOID_KEYWORD:       return true;
    case K::IMPORT_KEYWORD:
        return Peek(1).kind_ == K::OPEN_PAREN_TOKEN || Peek(1).kind_ == K::DOT_TOKEN;
    default: return UnaryOperator() || Precedence(kind) != 0;
    }
}

}
