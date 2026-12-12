/**
 * @file lex-keyword-rule.h
 * @brief Describes immutable version gates on a keyword-trie accepting state.
 */

#ifndef GLSL_LEX_KEYWORD_RULE_H
#define GLSL_LEX_KEYWORD_RULE_H

#include <cstdint>
#include "lex-token-kind.h"

namespace GLSL {

/**
 * @brief Eight-byte read-only rule using one bit per supported language version.
 */
struct LexKeywordRule {
    /**
     * @brief Kind emitted while the selected language's keyword threshold is active.
     */
    LexTokenKind kind_;

    /**
     * @brief Desktop versions classifying the spelling as a keyword.
     */
    std::uint16_t glsl_keywords_;

    /**
     * @brief Desktop versions reserving the spelling.
     */
    std::uint16_t glsl_reserved_;

    /**
     * @brief ESSL versions classifying the spelling as a keyword.
     */
    std::uint8_t essl_keywords_;

    /**
     * @brief ESSL versions reserving the spelling.
     */
    std::uint8_t essl_reserved_;
};

static_assert(sizeof(LexKeywordRule) == 8, "Keyword policy is stored in eight read-only bytes");
}
#endif
