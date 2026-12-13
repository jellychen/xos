/**
 * @file sp-logical-and.h
 * @brief Match the LogicalAnd operator group.
 */

#ifndef TSCC_PARSER_SP_LOGICAL_AND_H
#define TSCC_PARSER_SP_LOGICAL_AND_H

#include "../ast/ir-kind.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Match the LogicalAnd group at binding power 5.
 * @code
 * <LogicalAnd> ::= "&&"
 * @endcode
 * @param kind Reassembled operator token.
 * @return True for a member of this group.
 */
[[nodiscard]] constexpr bool LogicalAnd(Kind kind) noexcept {
    return kind == Kind::AMPERSAND_AMPERSAND_TOKEN;
}

}

#endif
