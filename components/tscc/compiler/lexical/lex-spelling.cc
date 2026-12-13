/**
 * @file lex-spelling.cc
 * @brief Allocation-free keyword and punctuation dispatch.
 */

#include "lex-spelling.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Match a complete identifier against the grammar's reserved spellings.
 * @param text Identifier after Unicode escape decoding.
 * @return Keyword category or Identifier.
 */
Kind Keyword(std::string_view text) noexcept {
    if (text.empty() || text.size() > 11) {
        return Kind::IDENTIFIER;
    }

    switch (text.front()) {
    case 'a':
        if (text == kSpellings[static_cast<size_t>(Kind::ABSTRACT_KEYWORD)]) {
            return Kind::ABSTRACT_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::ACCESSOR_KEYWORD)]) {
            return Kind::ACCESSOR_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::ASSERTS_KEYWORD)]) {
            return Kind::ASSERTS_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::ASSERT_KEYWORD)]) {
            return Kind::ASSERT_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::ASYNC_KEYWORD)]) {
            return Kind::ASYNC_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::AWAIT_KEYWORD)]) {
            return Kind::AWAIT_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::ANY_KEYWORD)]) {
            return Kind::ANY_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::AS_KEYWORD)]) {
            return Kind::AS_KEYWORD;
        }
        break;
    case 'b':
        if (text == kSpellings[static_cast<size_t>(Kind::BOOLEAN_KEYWORD)]) {
            return Kind::BOOLEAN_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::BIG_INT_KEYWORD)]) {
            return Kind::BIG_INT_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::BREAK_KEYWORD)]) {
            return Kind::BREAK_KEYWORD;
        }
        break;
    case 'c':
        if (text == kSpellings[static_cast<size_t>(Kind::CONSTRUCTOR_KEYWORD)]) {
            return Kind::CONSTRUCTOR_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::CONTINUE_KEYWORD)]) {
            return Kind::CONTINUE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::CATCH_KEYWORD)]) {
            return Kind::CATCH_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::CLASS_KEYWORD)]) {
            return Kind::CLASS_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::CONST_KEYWORD)]) {
            return Kind::CONST_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::CASE_KEYWORD)]) {
            return Kind::CASE_KEYWORD;
        }
        break;
    case 'd':
        if (text == kSpellings[static_cast<size_t>(Kind::DEBUGGER_KEYWORD)]) {
            return Kind::DEBUGGER_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::DEFAULT_KEYWORD)]) {
            return Kind::DEFAULT_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::DECLARE_KEYWORD)]) {
            return Kind::DECLARE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::DELETE_KEYWORD)]) {
            return Kind::DELETE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::DEFER_KEYWORD)]) {
            return Kind::DEFER_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::DO_KEYWORD)]) {
            return Kind::DO_KEYWORD;
        }
        break;
    case 'e':
        if (text == kSpellings[static_cast<size_t>(Kind::EXTENDS_KEYWORD)]) {
            return Kind::EXTENDS_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::EXPORT_KEYWORD)]) {
            return Kind::EXPORT_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::ELSE_KEYWORD)]) {
            return Kind::ELSE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::ENUM_KEYWORD)]) {
            return Kind::ENUM_KEYWORD;
        }
        break;
    case 'f':
        if (text == kSpellings[static_cast<size_t>(Kind::FUNCTION_KEYWORD)]) {
            return Kind::FUNCTION_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::FINALLY_KEYWORD)]) {
            return Kind::FINALLY_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::FALSE_KEYWORD)]) {
            return Kind::FALSE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::FROM_KEYWORD)]) {
            return Kind::FROM_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::FOR_KEYWORD)]) {
            return Kind::FOR_KEYWORD;
        }
        break;
    case 'g':
        if (text == kSpellings[static_cast<size_t>(Kind::GLOBAL_KEYWORD)]) {
            return Kind::GLOBAL_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::GET_KEYWORD)]) {
            return Kind::GET_KEYWORD;
        }
        break;
    case 'i':
        if (text == kSpellings[static_cast<size_t>(Kind::INSTANCE_OF_KEYWORD)]) {
            return Kind::INSTANCE_OF_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::IMPLEMENTS_KEYWORD)]) {
            return Kind::IMPLEMENTS_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::INTERFACE_KEYWORD)]) {
            return Kind::INTERFACE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::INTRINSIC_KEYWORD)]) {
            return Kind::INTRINSIC_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::IMPORT_KEYWORD)]) {
            return Kind::IMPORT_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::INFER_KEYWORD)]) {
            return Kind::INFER_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::IF_KEYWORD)]) {
            return Kind::IF_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::IN_KEYWORD)]) {
            return Kind::IN_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::IS_KEYWORD)]) {
            return Kind::IS_KEYWORD;
        }
        break;
    case 'k':
        if (text == kSpellings[static_cast<size_t>(Kind::KEY_OF_KEYWORD)]) {
            return Kind::KEY_OF_KEYWORD;
        }
        break;
    case 'l':
        if (text == kSpellings[static_cast<size_t>(Kind::LET_KEYWORD)]) {
            return Kind::LET_KEYWORD;
        }
        break;
    case 'm':
        if (text == kSpellings[static_cast<size_t>(Kind::MODULE_KEYWORD)]) {
            return Kind::MODULE_KEYWORD;
        }
        break;
    case 'n':
        if (text == kSpellings[static_cast<size_t>(Kind::NAMESPACE_KEYWORD)]) {
            return Kind::NAMESPACE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::NUMBER_KEYWORD)]) {
            return Kind::NUMBER_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::NEVER_KEYWORD)]) {
            return Kind::NEVER_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::NULL_KEYWORD)]) {
            return Kind::NULL_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::NEW_KEYWORD)]) {
            return Kind::NEW_KEYWORD;
        }
        break;
    case 'o':
        if (text == kSpellings[static_cast<size_t>(Kind::OVERRIDE_KEYWORD)]) {
            return Kind::OVERRIDE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::OBJECT_KEYWORD)]) {
            return Kind::OBJECT_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::OUT_KEYWORD)]) {
            return Kind::OUT_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::OF_KEYWORD)]) {
            return Kind::OF_KEYWORD;
        }
        break;
    case 'p':
        if (text == kSpellings[static_cast<size_t>(Kind::PROTECTED_KEYWORD)]) {
            return Kind::PROTECTED_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::PACKAGE_KEYWORD)]) {
            return Kind::PACKAGE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::PRIVATE_KEYWORD)]) {
            return Kind::PRIVATE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::PUBLIC_KEYWORD)]) {
            return Kind::PUBLIC_KEYWORD;
        }
        break;
    case 'r':
        if (text == kSpellings[static_cast<size_t>(Kind::READONLY_KEYWORD)]) {
            return Kind::READONLY_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::REQUIRE_KEYWORD)]) {
            return Kind::REQUIRE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::RETURN_KEYWORD)]) {
            return Kind::RETURN_KEYWORD;
        }
        break;
    case 's':
        if (text == kSpellings[static_cast<size_t>(Kind::SATISFIES_KEYWORD)]) {
            return Kind::SATISFIES_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::SWITCH_KEYWORD)]) {
            return Kind::SWITCH_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::STATIC_KEYWORD)]) {
            return Kind::STATIC_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::STRING_KEYWORD)]) {
            return Kind::STRING_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::SYMBOL_KEYWORD)]) {
            return Kind::SYMBOL_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::SUPER_KEYWORD)]) {
            return Kind::SUPER_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::SET_KEYWORD)]) {
            return Kind::SET_KEYWORD;
        }
        break;
    case 't':
        if (text == kSpellings[static_cast<size_t>(Kind::TYPE_OF_KEYWORD)]) {
            return Kind::TYPE_OF_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::THROW_KEYWORD)]) {
            return Kind::THROW_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::THIS_KEYWORD)]) {
            return Kind::THIS_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::TRUE_KEYWORD)]) {
            return Kind::TRUE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::TYPE_KEYWORD)]) {
            return Kind::TYPE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::TRY_KEYWORD)]) {
            return Kind::TRY_KEYWORD;
        }
        break;
    case 'u':
        if (text == kSpellings[static_cast<size_t>(Kind::UNDEFINED_KEYWORD)]) {
            return Kind::UNDEFINED_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::UNKNOWN_KEYWORD)]) {
            return Kind::UNKNOWN_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::UNIQUE_KEYWORD)]) {
            return Kind::UNIQUE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::USING_KEYWORD)]) {
            return Kind::USING_KEYWORD;
        }
        break;
    case 'v':
        if (text == kSpellings[static_cast<size_t>(Kind::VOID_KEYWORD)]) {
            return Kind::VOID_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::VAR_KEYWORD)]) {
            return Kind::VAR_KEYWORD;
        }
        break;
    case 'w':
        if (text == kSpellings[static_cast<size_t>(Kind::WHILE_KEYWORD)]) {
            return Kind::WHILE_KEYWORD;
        }
        if (text == kSpellings[static_cast<size_t>(Kind::WITH_KEYWORD)]) {
            return Kind::WITH_KEYWORD;
        }
        break;
    case 'y':
        if (text == kSpellings[static_cast<size_t>(Kind::YIELD_KEYWORD)]) {
            return Kind::YIELD_KEYWORD;
        }
        break;
    default: break;
    }
    return Kind::IDENTIFIER;
}

/**
 * @brief Prefer longer punctuators except for right angles, which the parser combines.
 * @param text Nonempty suffix starting at the candidate token.
 * @param jsx Enable JSX closing tags.
 * @return Punctuation category or Unknown.
 */
Kind Punctuation(std::string_view text, bool jsx) noexcept {
    switch (text.front()) {
    case '!':
        if (text.starts_with(
                kSpellings[static_cast<size_t>(Kind::EXCLAMATION_EQUALS_EQUALS_TOKEN)])) {
            return Kind::EXCLAMATION_EQUALS_EQUALS_TOKEN;
        }
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::EXCLAMATION_EQUALS_TOKEN)])) {
            return Kind::EXCLAMATION_EQUALS_TOKEN;
        }
        return Kind::EXCLAMATION_TOKEN;
    case '#': return Kind::HASH_TOKEN;
    case '%':
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::PERCENT_EQUALS_TOKEN)])) {
            return Kind::PERCENT_EQUALS_TOKEN;
        }
        return Kind::PERCENT_TOKEN;
    case '&':
        if (text.starts_with(
                kSpellings[static_cast<size_t>(Kind::AMPERSAND_AMPERSAND_EQUALS_TOKEN)])) {
            return Kind::AMPERSAND_AMPERSAND_EQUALS_TOKEN;
        }
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::AMPERSAND_AMPERSAND_TOKEN)])) {
            return Kind::AMPERSAND_AMPERSAND_TOKEN;
        }
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::AMPERSAND_EQUALS_TOKEN)])) {
            return Kind::AMPERSAND_EQUALS_TOKEN;
        }
        return Kind::AMPERSAND_TOKEN;
    case '(': return Kind::OPEN_PAREN_TOKEN;
    case ')': return Kind::CLOSE_PAREN_TOKEN;
    case '*':
        if (text.starts_with(
                kSpellings[static_cast<size_t>(Kind::ASTERISK_ASTERISK_EQUALS_TOKEN)])) {
            return Kind::ASTERISK_ASTERISK_EQUALS_TOKEN;
        }
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::ASTERISK_ASTERISK_TOKEN)])) {
            return Kind::ASTERISK_ASTERISK_TOKEN;
        }
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::ASTERISK_EQUALS_TOKEN)])) {
            return Kind::ASTERISK_EQUALS_TOKEN;
        }
        return Kind::ASTERISK_TOKEN;
    case '+':
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::PLUS_PLUS_TOKEN)])) {
            return Kind::PLUS_PLUS_TOKEN;
        }
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::PLUS_EQUALS_TOKEN)])) {
            return Kind::PLUS_EQUALS_TOKEN;
        }
        return Kind::PLUS_TOKEN;
    case ',': return Kind::COMMA_TOKEN;
    case '-':
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::MINUS_MINUS_TOKEN)])) {
            return Kind::MINUS_MINUS_TOKEN;
        }
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::MINUS_EQUALS_TOKEN)])) {
            return Kind::MINUS_EQUALS_TOKEN;
        }
        return Kind::MINUS_TOKEN;
    case '.':
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::DOT_DOT_DOT_TOKEN)])) {
            return Kind::DOT_DOT_DOT_TOKEN;
        }
        return Kind::DOT_TOKEN;
    case '/':
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::SLASH_EQUALS_TOKEN)])) {
            return Kind::SLASH_EQUALS_TOKEN;
        }
        return Kind::SLASH_TOKEN;
    case ':': return Kind::COLON_TOKEN;
    case ';': return Kind::SEMICOLON_TOKEN;
    case '<':
        if (text.starts_with(
                kSpellings[static_cast<size_t>(Kind::LESS_THAN_LESS_THAN_EQUALS_TOKEN)])) {
            return Kind::LESS_THAN_LESS_THAN_EQUALS_TOKEN;
        }
        if (jsx && (text.size() < 3 || text[2] != '*') &&
            text.starts_with(kSpellings[static_cast<size_t>(Kind::LESS_THAN_SLASH_TOKEN)])) {
            return Kind::LESS_THAN_SLASH_TOKEN;
        }
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::LESS_THAN_EQUALS_TOKEN)])) {
            return Kind::LESS_THAN_EQUALS_TOKEN;
        }
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::LESS_THAN_LESS_THAN_TOKEN)])) {
            return Kind::LESS_THAN_LESS_THAN_TOKEN;
        }
        return Kind::LESS_THAN_TOKEN;
    case '=':
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::EQUALS_EQUALS_EQUALS_TOKEN)])) {
            return Kind::EQUALS_EQUALS_EQUALS_TOKEN;
        }
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::EQUALS_EQUALS_TOKEN)])) {
            return Kind::EQUALS_EQUALS_TOKEN;
        }
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::EQUALS_GREATER_THAN_TOKEN)])) {
            return Kind::EQUALS_GREATER_THAN_TOKEN;
        }
        return Kind::EQUALS_TOKEN;
    case '>': return Kind::GREATER_THAN_TOKEN;
    case '?':
        if (text.starts_with(
                kSpellings[static_cast<size_t>(Kind::QUESTION_QUESTION_EQUALS_TOKEN)])) {
            return Kind::QUESTION_QUESTION_EQUALS_TOKEN;
        }
        if ((text.size() < 3 || text[2] < '0' || text[2] > '9') &&
            text.starts_with(kSpellings[static_cast<size_t>(Kind::QUESTION_DOT_TOKEN)])) {
            return Kind::QUESTION_DOT_TOKEN;
        }
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::QUESTION_QUESTION_TOKEN)])) {
            return Kind::QUESTION_QUESTION_TOKEN;
        }
        return Kind::QUESTION_TOKEN;
    case '@': return Kind::AT_TOKEN;
    case '[': return Kind::OPEN_BRACKET_TOKEN;
    case ']': return Kind::CLOSE_BRACKET_TOKEN;
    case '^':
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::CARET_EQUALS_TOKEN)])) {
            return Kind::CARET_EQUALS_TOKEN;
        }
        return Kind::CARET_TOKEN;
    case '`': return Kind::BACKTICK_TOKEN;
    case '{': return Kind::OPEN_BRACE_TOKEN;
    case '|':
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::BAR_BAR_EQUALS_TOKEN)])) {
            return Kind::BAR_BAR_EQUALS_TOKEN;
        }
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::BAR_BAR_TOKEN)])) {
            return Kind::BAR_BAR_TOKEN;
        }
        if (text.starts_with(kSpellings[static_cast<size_t>(Kind::BAR_EQUALS_TOKEN)])) {
            return Kind::BAR_EQUALS_TOKEN;
        }
        return Kind::BAR_TOKEN;
    case '}': return Kind::CLOSE_BRACE_TOKEN;
    case '~': return Kind::TILDE_TOKEN;
    default:  return Kind::UNKNOWN;
    }
}

}
