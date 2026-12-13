/**
 * @file sp-multiplicative.h
 * @brief Match the Multiplicative operator group.
 */

#ifndef TSCC_PARSER_SP_MULTIPLICATIVE_H
#define TSCC_PARSER_SP_MULTIPLICATIVE_H

#include "../ast/ir-kind.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Match the Multiplicative group at binding power 13.
 * @code
 * <Multiplicative> ::= "*"
 *     | "/"
 *     | "%"
 * @endcode
 * @param kind Reassembled operator token.
 * @return True for a member of this group.
 */
[[nodiscard]] constexpr bool Multiplicative(Kind kind) noexcept {
    return kind == Kind::ASTERISK_TOKEN || kind == Kind::SLASH_TOKEN || kind == Kind::PERCENT_TOKEN;
}

}

#endif
