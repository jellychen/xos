/**
 * @file lex-token.h
 * @brief Stores only token type and source coordinates, with no allocation or owned spelling.
 */

#ifndef GLSL_LEX_TOKEN_H
#define GLSL_LEX_TOKEN_H

#include <cstdint>
#include "lex-token-kind.h"

namespace GLSL {

/**
 * @brief Trivially copyable token referencing the caller-owned original source bytes.
 */
struct LexToken {
    /**
     * @brief Zero-based absolute byte offset of the token's first original character.
     */
    std::uint32_t offset_ = 0;

    /**
     * @brief Original byte span length, including intervening removed continuations.
     */
    std::uint32_t length_ = 0;

    /**
     * @brief One-based physical line of the token's first original character.
     */
    std::uint32_t line_ = 1;

    /**
     * @brief Zero-based byte offset within that physical line.
     */
    std::uint32_t line_offset_ = 0;

    /**
     * @brief Concrete token kind; broad category is derived without another stored field.
     */
    LexTokenKind kind_ = LexTokenKind::END_OF_INPUT;
};

static_assert(sizeof(LexToken) == 20, "A token contains five compact fields and alignment padding");
}
#endif
