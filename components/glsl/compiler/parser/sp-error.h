/**
 * @file sp-error.h
 * @brief Exposes the first source or token-stream error without allocating a diagnostic string.
 */

#ifndef GLSL_SP_ERROR_H
#define GLSL_SP_ERROR_H

#include <string_view>
#include "../lexical/lex-token.h"

namespace GLSL {

/**
 * @brief Describes the location and expectation that caused parsing to stop.
 */
struct ParserError {
    /**
     * @brief Unexpected token, including EOF for missing trailing syntax.
     */
    LexToken token_;

    /**
     * @brief Specific expected token when the production requires one.
     */
    LexTokenKind expected_ = LexTokenKind::END_OF_INPUT;

    /**
     * @brief Static diagnostic text. An empty view means parsing succeeded.
     */
    std::string_view message_;
};

}

#endif
