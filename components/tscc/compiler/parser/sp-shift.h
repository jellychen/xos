/**
 * @file sp-shift.h
 * @brief Match the Shift operator group.
 */

#ifndef TSCC_PARSER_SP_SHIFT_H
#define TSCC_PARSER_SP_SHIFT_H

#include "../ast/ir-kind.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Match the Shift group at binding power 11.
 * @code
 * <Shift> ::= "<<"
 *     | ">>"
 *     | ">>>"
 * @endcode
 * @param kind Reassembled operator token.
 * @return True for a member of this group.
 */
[[nodiscard]] constexpr bool Shift(Kind kind) noexcept {
    return kind == Kind::LESS_THAN_LESS_THAN_TOKEN ||
           kind == Kind::GREATER_THAN_GREATER_THAN_TOKEN ||
           kind == Kind::GREATER_THAN_GREATER_THAN_GREATER_THAN_TOKEN;
}

}

#endif
