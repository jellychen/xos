/**
 * @file sp-logical-or.h
 * @brief Match the LogicalOr operator group.
 */

#ifndef TSCC_PARSER_SP_LOGICAL_OR_H
#define TSCC_PARSER_SP_LOGICAL_OR_H

#include "../ast/ir-kind.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Match the LogicalOr group at binding power 4.
 * @code
 * <LogicalOr> ::= "||"
 *     | "??"
 * @endcode
 * @param kind Reassembled operator token.
 * @return True for a member of this group.
 */
[[nodiscard]] constexpr bool LogicalOr(Kind kind) noexcept {
    return kind == Kind::BAR_BAR_TOKEN || kind == Kind::QUESTION_QUESTION_TOKEN;
}

}

#endif
