/**
 * @file sp-power.h
 * @brief Match the Power operator group.
 */

#ifndef TSCC_PARSER_SP_POWER_H
#define TSCC_PARSER_SP_POWER_H

#include "../ast/ir-kind.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Match the Power group at binding power 14.
 * @code
 * <Power> ::= "**"
 * @endcode
 * @param kind Reassembled operator token.
 * @return True for a member of this group.
 */
[[nodiscard]] constexpr bool Power(Kind kind) noexcept {
    return kind == Kind::ASTERISK_ASTERISK_TOKEN;
}

}

#endif
