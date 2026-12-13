/**
 * @file pp-spelling.h
 * @brief TypeScript macro adapter spellings, distinct from reserved TypeScript words.
 */

#ifndef TSCC_PREPROCESSER_PP_SPELLING_H
#define TSCC_PREPROCESSER_PP_SPELLING_H

#include "pp-strings.h"

#include <string_view>

namespace XOS::TSCC::PP {

/**
 * @brief Recognized directive introducers and predefined object-like macros.
 */
inline constexpr std::string_view kDefine       = Text::kDirectiveDefine;
inline constexpr std::string_view kDirectives[] = {
    Text::kDirectiveIf,
    Text::kDirectiveElse,
    Text::kDirectiveElif,
    Text::kDirectiveEndif,
    Text::kDirectiveIfdef,
    Text::kDirectiveIfndef,
    kDefine,
    Text::kDirectiveUndef,
    Text::kDirectiveError,
    Text::kDirectiveInclude,
    Text::kDirectivePragma,
    Text::kDirectiveLine,
};
inline constexpr std::string_view kBuiltins[] = {
    Text::kBuiltinLine,
    Text::kBuiltinFile,
    Text::kBuiltinVersion};

/**
 * @brief Marker prefix, source whitespace, paste and line continuation syntax.
 */
inline constexpr char             kMarkerPrefix[] = "TSCCOpaque";
inline constexpr std::string_view kWhitespace     = " \t\r\n";
inline constexpr std::string_view kNewlines       = Text::kLineBreaks;
inline constexpr std::string_view kPaste          = Text::kPaste;
inline constexpr std::string_view kContinuation   = Text::kBackslash;

}

#endif
