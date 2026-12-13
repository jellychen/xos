/**
 * @file sp-assignment-operator.h
 * @brief Match the AssignmentOperator operator group.
 */

#ifndef TSCC_PARSER_SP_ASSIGNMENT_OPERATOR_H
#define TSCC_PARSER_SP_ASSIGNMENT_OPERATOR_H

#include "../ast/ir-kind.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Match the AssignmentOperator group at binding power 2.
 * @code
 * <AssignmentOperator> ::= "="
 *     | "+="
 *     | "-="
 *     | "*="
 *     | "/="
 *     | "%="
 *     | "**="
 *     | "&="
 *     | "|="
 *     | "^="
 *     | "&&="
 *     | "||="
 *     | "??="
 *     | "<<="
 *     | ">>="
 *     | ">>>="
 * @endcode
 * @param kind Reassembled operator token.
 * @return True for a member of this group.
 */
[[nodiscard]] constexpr bool AssignmentOperator(Kind kind) noexcept {
    return kind == Kind::EQUALS_TOKEN || kind == Kind::PLUS_EQUALS_TOKEN ||
           kind == Kind::MINUS_EQUALS_TOKEN || kind == Kind::ASTERISK_EQUALS_TOKEN ||
           kind == Kind::SLASH_EQUALS_TOKEN || kind == Kind::PERCENT_EQUALS_TOKEN ||
           kind == Kind::ASTERISK_ASTERISK_EQUALS_TOKEN || kind == Kind::AMPERSAND_EQUALS_TOKEN ||
           kind == Kind::BAR_EQUALS_TOKEN || kind == Kind::CARET_EQUALS_TOKEN ||
           kind == Kind::AMPERSAND_AMPERSAND_EQUALS_TOKEN || kind == Kind::BAR_BAR_EQUALS_TOKEN ||
           kind == Kind::QUESTION_QUESTION_EQUALS_TOKEN ||
           kind == Kind::LESS_THAN_LESS_THAN_EQUALS_TOKEN ||
           kind == Kind::GREATER_THAN_GREATER_THAN_EQUALS_TOKEN ||
           kind == Kind::GREATER_THAN_GREATER_THAN_GREATER_THAN_EQUALS_TOKEN;
}

}

#endif
