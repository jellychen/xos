/**
 * @file markdown-parser.h
 * @brief Converts CommonMark and GFM source into native rich display runs.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_PARSER_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_PARSER_H

#include "markdown-style.h"
#include "rich-text-run.h"

#include "common/thread/stop-token-value.h"

#include <filesystem>
#include <optional>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Read a UTF-8 Markdown source file with the same size limit as the parser.
 * @param path Local file selected by the application.
 * @return Owned source, or no value on I/O or size failure.
 */
[[nodiscard]] std::optional<std::string> ReadMarkdownFile(const std::filesystem::path& path);

/**
 * @brief Translate parsed blocks and inline spans to a single selectable Skia document.
 * @param markdown Borrowed UTF-8 Markdown.
 * @param style Theme snapshot for projected runs.
 * @param images Optional application resolver for local or preloaded raster assets.
 * @param stop Worker cancellation, when parsing on behalf of a live preview.
 * @param directory Mounted document directory for relative images without a custom resolver.
 * @return Owned runs, or no value when parsing or resource validation fails.
 */
[[nodiscard]] std::optional<std::vector<RichTextRun>> ParseMarkdown(
    std::string_view             markdown,
    const MarkdownStyle&         style,
    const MarkdownImageResolver& images,
    Common::StopToken            stop      = {},
    const std::filesystem::path& directory = {});

}

#endif
