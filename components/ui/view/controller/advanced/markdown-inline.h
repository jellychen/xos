/**
 * @file markdown-inline.h
 * @brief Parses inline Markdown, reference labels, and link destinations.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_INLINE_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_INLINE_H

#include "markdown-syntax.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Reference destinations indexed by the normalized source label.
 */
using MarkdownReferences = std::unordered_map<std::string, std::string>;

/**
 * @brief Apply Markdown backslash escapes and entity decoding to display text.
 * @param value Source bytes outside of a code span or fence.
 * @return Decoded UTF-8.
 */
[[nodiscard]] std::string DecodeMarkdownText(std::string_view value);

/**
 * @brief Normalize a link reference label for comparison.
 * @param value Text between reference brackets.
 * @return Whitespace-collapsed, case-folded label.
 */
[[nodiscard]] std::string NormalizeMarkdownReference(std::string_view value);

/**
 * @brief Read a bare or angle-bracketed link destination.
 * @param value Source starting at the destination.
 * @return Borrowed destination and the number of input bytes consumed, or no value.
 */
[[nodiscard]] std::optional<std::pair<std::string_view, std::size_t>> ReadMarkdownDestination(
    std::string_view value);

/**
 * @brief Read the optional quoted title shared by link and reference definitions.
 * @param value Source starting at the title delimiter.
 * @return Bytes consumed, or no value if the title is unfinished or missing.
 */
[[nodiscard]] std::optional<std::size_t> ReadMarkdownLinkTitle(std::string_view value);

/**
 * @brief Emit decoded text and balanced marks from a block's inline content.
 * @param source Inline block content and normalized line boundaries.
 * @param references Definitions collected from the entire document.
 * @param sink Receiver that builds the native runs.
 */
void ParseMarkdownInline(
    std::string_view          source,
    const MarkdownReferences& references,
    MarkdownSyntaxSink&       sink);

}

#endif
