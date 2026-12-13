/**
 * @file lex-scanner.h
 * @brief UTF-8 source scanning with UTF-16 token coordinates.
 */

#ifndef TSCC_LEXICAL_LEX_SCANNER_H
#define TSCC_LEXICAL_LEX_SCANNER_H

#include "lex-token.h"

#include <memory_resource>
#include <vector>

namespace XOS::TSCC {

/**
 * @brief Scan into an arena-backed stream including EOF.
 * @param source Borrowed UTF-8 text that must outlive the stream.
 * @param tokens Destination cleared before scanning.
 * @param contextual Enable regular expression and template rescans.
 * @param trivia Emit comments and whitespace as separate tokens.
 * @param jsx Enable JSX closing tags in the scanner.
 */
void Scan(
    std::string_view         source,
    std::pmr::vector<Token>& tokens,
    bool                     contextual = true,
    bool                     trivia     = false,
    bool                     jsx        = false);

/**
 * @brief Scan into a standard vector including EOF.
 * @param source Borrowed UTF-8 text that must outlive the stream.
 * @param tokens Destination cleared before scanning.
 * @param contextual Enable regular expression and template rescans.
 * @param trivia Emit comments and whitespace as separate tokens.
 * @param jsx Enable JSX closing tags in the scanner.
 */
void Scan(
    std::string_view    source,
    std::vector<Token>& tokens,
    bool                contextual = true,
    bool                trivia     = false,
    bool                jsx        = false);
}

#endif
