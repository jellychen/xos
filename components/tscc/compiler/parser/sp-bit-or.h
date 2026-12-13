/**
 * @file sp-bit-or.h
 * @brief Match the BitOr operator group.
 */

#ifndef TSCC_PARSER_SP_BIT_OR_H
#define TSCC_PARSER_SP_BIT_OR_H

#include "../ast/ir-kind.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Match the BitOr group at binding power 6.
 * @code
 * <BitOr> ::= "|"
 * @endcode
 * @param kind Reassembled operator token.
 * @return True for a member of this group.
 */
[[nodiscard]] constexpr bool BitOr(Kind kind) noexcept {
    return kind == Kind::BAR_TOKEN;
}

}

#endif
