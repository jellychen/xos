/**
 * @file sp-type-relation.h
 * @brief Match the TypeRelation operator group.
 */

#ifndef TSCC_PARSER_SP_TYPE_RELATION_H
#define TSCC_PARSER_SP_TYPE_RELATION_H

#include "../ast/ir-kind.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Match the TypeRelation group at binding power 10.
 * @code
 * <TypeRelation> ::= "as"
 *     | "satisfies"
 * @endcode
 * @param kind Reassembled operator token.
 * @return True for a member of this group.
 */
[[nodiscard]] constexpr bool TypeRelation(Kind kind) noexcept {
    return kind == Kind::AS_KEYWORD || kind == Kind::SATISFIES_KEYWORD;
}

}

#endif
