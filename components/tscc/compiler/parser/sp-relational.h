/**
 * @file sp-relational.h
 * @brief Match the Relational operator group.
 */

#ifndef TSCC_PARSER_SP_RELATIONAL_H
#define TSCC_PARSER_SP_RELATIONAL_H

#include "../ast/ir-kind.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Match the Relational group at binding power 10.
 * @code
 * <Relational> ::= "<"
 *     | ">"
 *     | "<="
 *     | ">="
 *     | "instanceof"
 *     | "in"
 * @endcode
 * @param kind Reassembled operator token.
 * @return True for a member of this group.
 */
[[nodiscard]] constexpr bool Relational(Kind kind) noexcept {
    return kind == Kind::LESS_THAN_TOKEN || kind == Kind::GREATER_THAN_TOKEN ||
           kind == Kind::LESS_THAN_EQUALS_TOKEN || kind == Kind::GREATER_THAN_EQUALS_TOKEN ||
           kind == Kind::INSTANCE_OF_KEYWORD || kind == Kind::IN_KEYWORD;
}

}

#endif
