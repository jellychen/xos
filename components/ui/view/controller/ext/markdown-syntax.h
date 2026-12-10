/**
 * @file markdown-syntax.h
 * @brief Carries native Markdown parsing events to the rich text renderer.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_SYNTAX_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_SYNTAX_H

#include "common/thread/stop-token-value.h"

#include <string_view>

namespace XOS::UI::Detail {

/**
 * @brief Block types emitted by the Markdown reader.
 */
enum class MarkdownBlockKind {
    QUOTE,
    BULLET_LIST,
    ORDERED_LIST,
    ITEM,
    HEADING,
    CODE,
    PARAGRAPH,
    RULE,
    TABLE,
    ROW,
    HEADER_CELL,
    CELL,
};

/**
 * @brief Inline marks and attachments emitted in visual order.
 */
enum class MarkdownSpanKind {
    EMPHASIS,
    STRONG,
    STRIKE,
    CODE,
    LINK,
    IMAGE
};

/**
 * @brief Separates styled text from explicit and implicit line breaks.
 */
enum class MarkdownTextKind {
    TEXT,
    CODE,
    SOFT_BREAK,
    HARD_BREAK
};

/**
 * @brief Paragraph alignment from a GFM table delimiter cell.
 */
enum class MarkdownColumnAlignment {
    LEFT,
    CENTER,
    RIGHT
};

/**
 * @brief Data associated with opening a native Markdown block.
 */
struct MarkdownBlock {
    /**
     * @brief Structural role of the block.
     */
    MarkdownBlockKind kind_;

    /**
     * @brief Heading level or ordered-list starting number, when applicable.
     */
    unsigned number_ = 0;

    /**
     * @brief True for lists without blank separating lines between item blocks.
     */
    bool tight_ = false;

    /**
     * @brief Task state, with zero for non-task items and a space for an unchecked task.
     */
    char task_ = 0;

    /**
     * @brief Alignment of a table cell.
     */
    MarkdownColumnAlignment alignment_ = MarkdownColumnAlignment::LEFT;
};

/**
 * @brief Receives balanced block and inline events during one document parse.
 */
class MarkdownSyntaxSink {
public:

    /**
     * @brief Release the receiver.
     */
    virtual ~MarkdownSyntaxSink() = default;

    /**
     * @brief Enter a block.
     * @param block Role and associated metadata.
     */
    virtual void EnterBlock(MarkdownBlock block) = 0;

    /**
     * @brief Leave the innermost block.
     * @param kind Role of the ending block.
     */
    virtual void LeaveBlock(MarkdownBlockKind kind) = 0;

    /**
     * @brief Start an inline mark.
     * @param kind Role of the mark.
     * @param destination Decoded link or image path, borrowed for this call.
     */
    virtual void EnterSpan(MarkdownSpanKind kind, std::string_view destination = {}) = 0;

    /**
     * @brief End the innermost inline mark.
     * @param kind Role of the ending mark.
     */
    virtual void LeaveSpan(MarkdownSpanKind kind) = 0;

    /**
     * @brief Deliver text or a line break.
     * @param kind Interpretation of the fragment.
     * @param value Borrowed display bytes, valid during the callback.
     */
    virtual void Text(MarkdownTextKind kind, std::string_view value = {}) = 0;
};

/**
 * @brief Parse Markdown blocks before resolving inline marks and reference links.
 * @param source Validated UTF-8 input.
 * @param sink Receiver that builds native rich text.
 * @param stop Request to stop before dispatching the rest of the document. The sink must
 *             discard all accumulated output if cancellation is requested.
 */
void ParseMarkdownSyntax(
    std::string_view    source,
    MarkdownSyntaxSink& sink,
    Common::StopToken   stop = {});

}

#endif
