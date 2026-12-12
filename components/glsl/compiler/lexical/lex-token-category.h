/**
 * @file lex-token-category.h
 * @brief Groups concrete token kinds without storing redundant category data per token.
 */

#ifndef GLSL_LEX_TOKEN_CATEGORY_H
#define GLSL_LEX_TOKEN_CATEGORY_H

#include <cstdint>

namespace GLSL {

/**
 * @brief Broad lexical classification derived from LexTokenKind.
 */
enum class LexTokenCategory : std::uint8_t {
    /**
     * @brief Stable end-of-source marker.
     */
    END,

    /**
     * @brief User, built-in, field or type-name identifier requiring parser interpretation.
     */
    IDENTIFIER,

    /**
     * @brief Active core-language keyword.
     */
    KEYWORD,

    /**
     * @brief Future-reserved word forbidden by the selected language version.
     */
    RESERVED,

    /**
     * @brief True or false literal.
     */
    BOOLEAN_LITERAL,

    /**
     * @brief Signed or unsigned integer spelling, without numeric conversion.
     */
    INTEGER_LITERAL,

    /**
     * @brief Float or double spelling, without numeric conversion.
     */
    FLOAT_LITERAL,

    /**
     * @brief Quoted string enabled by a lexical extension.
     */
    STRING_LITERAL,

    /**
     * @brief Operator, including compound assignments.
     */
    OPERATOR,

    /**
     * @brief Delimiter, separator or member-access punctuation.
     */
    PUNCTUATION,

    /**
     * @brief Whitespace, comment or standalone continuation.
     */
    TRIVIA,

    /**
     * @brief Opaque directive line; no macro expansion or directive evaluation is performed.
     */
    PREPROCESSOR,

    /**
     * @brief Invalid lexical construct or input configuration.
     */
    ERROR
};
}
#endif
