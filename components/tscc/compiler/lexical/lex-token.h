/**
 * @file lex-token.h
 * @brief Token ranges for source slicing and TypeScript position comparisons.
 */

#ifndef TSCC_LEXICAL_LEX_TOKEN_H
#define TSCC_LEXICAL_LEX_TOKEN_H

#include "../ast/ir-kind.h"

#include <string_view>

namespace XOS::TSCC {

/**
 * @brief A borrowed token valid while the UTF-8 source remains alive.
 */
struct Token {
    /**
     * @brief Lexical category before contextual reinterpretation.
     */
    Kind kind_;

    /**
     * @brief UTF-16 offsets including leading trivia, excluding trivia and past the spelling.
     */
    std::size_t pos_, start_, end_;

    /**
     * @brief Byte offset and spelling for lossless source slicing.
     */
    std::size_t      byte_;
    std::string_view text_;

    /**
     * @brief Whether a line terminator separates this token from its predecessor.
     */
    bool newline_;

    /**
     * @brief A documentation comment precedes this significant token.
     */
    bool js_doc_ = false;

    /**
     * @brief A leading documentation comment contains a deprecated tag.
     */
    bool deprecated_ = false;

    /**
     * @brief Missing closing quote, regular expression delimiter or comment terminator.
     */
    bool unterminated_ = false;

    /**
     * @brief One or more merge conflict markers occur in the leading trivia.
     */
    bool conflict_ = false;

    /**
     * @brief A JSDoc continuation star precedes this token.
     */
    bool doc_margin_ = false;
};
}

#endif
