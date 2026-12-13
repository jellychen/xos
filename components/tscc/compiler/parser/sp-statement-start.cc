/**
 * @file sp-statement-start.cc
 * @brief Predict the beginning of a statement during recovery.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Include misplaced catch and finally clauses to allow targeted diagnostics.
 * @return True when a statement recognizer can start at this token.
 */
bool Parser::StatementStart() const {
    switch (Peek().kind_) {
    case K::ACCESSOR_KEYWORD:
    case K::STATIC_KEYWORD:
    case K::READONLY_KEYWORD:
    case K::PRIVATE_KEYWORD:
    case K::PROTECTED_KEYWORD:
    case K::PUBLIC_KEYWORD:
        switch (Peek(1).kind_) {
        case K::VAR_KEYWORD:
        case K::CONST_KEYWORD:
        case K::LET_KEYWORD:
        case K::CLASS_KEYWORD:
        case K::FUNCTION_KEYWORD:
        case K::INTERFACE_KEYWORD:
        case K::ENUM_KEYWORD:
        case K::IMPORT_KEYWORD:
        case K::EXPORT_KEYWORD:
        case K::MODULE_KEYWORD:
        case K::NAMESPACE_KEYWORD:
        case K::TYPE_KEYWORD:      return true;
        default:                   return Peek(1).newline_ || Peek(1).kind_ < K::IDENTIFIER;
        }
    case K::SEMICOLON_TOKEN:
    case K::VAR_KEYWORD:
    case K::CONST_KEYWORD:
    case K::ENUM_KEYWORD:
    case K::IF_KEYWORD:
    case K::DO_KEYWORD:
    case K::WHILE_KEYWORD:
    case K::FOR_KEYWORD:
    case K::CONTINUE_KEYWORD:
    case K::BREAK_KEYWORD:
    case K::RETURN_KEYWORD:
    case K::WITH_KEYWORD:
    case K::SWITCH_KEYWORD:
    case K::THROW_KEYWORD:
    case K::TRY_KEYWORD:
    case K::DEBUGGER_KEYWORD:
    case K::CATCH_KEYWORD:
    case K::FINALLY_KEYWORD:  return true;
    case K::IMPORT_KEYWORD:
        return Peek(1).kind_ != K::NUMERIC_LITERAL && Peek(1).kind_ != K::COMMA_TOKEN;
    case K::EXPORT_KEYWORD:
        switch (Peek(1).kind_) {
        case K::THROW_KEYWORD:
        case K::SEMICOLON_TOKEN:
        case K::DEFER_KEYWORD:
        case K::IDENTIFIER:        return false;
        case K::ABSTRACT_KEYWORD:  return Peek(2).kind_ == K::CLASS_KEYWORD;
        case K::TYPE_KEYWORD:
        case K::INTERFACE_KEYWORD:
        case K::NAMESPACE_KEYWORD: return Peek(2).kind_ != K::NUMERIC_LITERAL;
        default:                   return true;
        }
    default: return ExpressionStart();
    }
}

}
