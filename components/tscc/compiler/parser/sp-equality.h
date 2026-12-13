/**
 * @file sp-equality.h
 * @brief Match the Equality operator group.
 */

#ifndef TSCC_PARSER_SP_EQUALITY_H
#define TSCC_PARSER_SP_EQUALITY_H

#include "../ast/ir-kind.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Match the Equality group at binding power 9.
 * @code
 * <Equality> ::= "=="
 *     | "!="
 *     | "==="
 *     | "!=="
 * @endcode
 * @param kind Reassembled operator token.
 * @return True for a member of this group.
 */
[[nodiscard]] constexpr bool Equality(Kind kind) noexcept {
    return kind == Kind::EQUALS_EQUALS_TOKEN || kind == Kind::EXCLAMATION_EQUALS_TOKEN ||
           kind == Kind::EQUALS_EQUALS_EQUALS_TOKEN ||
           kind == Kind::EXCLAMATION_EQUALS_EQUALS_TOKEN;
}

}

#endif
