/**
 * @file sp-bit-xor.h
 * @brief Match the BitXor operator group.
 */

#ifndef TSCC_PARSER_SP_BIT_XOR_H
#define TSCC_PARSER_SP_BIT_XOR_H

#include "../ast/ir-kind.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Match the BitXor group at binding power 7.
 * @code
 * <BitXor> ::= "^"
 * @endcode
 * @param kind Reassembled operator token.
 * @return True for a member of this group.
 */
[[nodiscard]] constexpr bool BitXor(Kind kind) noexcept {
    return kind == Kind::CARET_TOKEN;
}

}

#endif
