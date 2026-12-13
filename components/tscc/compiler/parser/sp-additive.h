/**
 * @file sp-additive.h
 * @brief Match the Additive operator group.
 */

#ifndef TSCC_PARSER_SP_ADDITIVE_H
#define TSCC_PARSER_SP_ADDITIVE_H

#include "../ast/ir-kind.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Match the Additive group at binding power 12.
 * @code
 * <Additive> ::= "+"
 *     | "-"
 * @endcode
 * @param kind Reassembled operator token.
 * @return True for a member of this group.
 */
[[nodiscard]] constexpr bool Additive(Kind kind) noexcept {
    return kind == Kind::PLUS_TOKEN || kind == Kind::MINUS_TOKEN;
}

}

#endif
