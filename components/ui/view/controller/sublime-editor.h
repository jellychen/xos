/**
 * @file sublime-editor.h
 * @brief Declares a multiline source editor built on the native text input control.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_SUBLIME_EDITOR_H
#define NXR_UI_VIEW_CONTROLLER_SUBLIME_EDITOR_H

#include "text-field.h"

namespace XOS::UI {

/**
 * @brief Source editor with a line gutter, syntax styling, search and indentation.
 */
class SublimeEditor final : public TextField {
public:

    /**
     * @brief Create an empty multiline source editor with room for large documents.
     */
    SublimeEditor();

    /**
     * @brief Apply an editor attribute or a standard text field property.
     * @param name Declarative attribute name.
     * @param value Attribute value borrowed for the duration of the call.
     * @return True when accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Select the next or preceding case-sensitive occurrence, wrapping at document ends.
     * @param needle UTF-8 search text.
     * @param backward True to search toward the beginning of the document.
     * @return True if a match was selected.
     */
    [[nodiscard]] bool Find(std::string_view needle, bool backward = false);

    /**
     * @brief Bring a logical source line into view and place the caret at its start.
     * @param line One-based line number.
     * @return True when the line exists.
     */
    [[nodiscard]] bool GoToLine(std::size_t line);

    /**
     * @brief Read the number of logical lines, including an empty final line.
     * @return Current one-based logical line count.
     */
    [[nodiscard]] std::size_t GetLineCount() const;

protected:

    /**
     * @brief Route Tab to indentation when enabled for this editor.
     * @return True to consume Tab instead of moving focus.
     */
    [[nodiscard]] bool AcceptsTabInput() const noexcept override;

    /**
     * @brief Apply source editing commands through the regular editor's undo transaction path.
     * @param event Native editing event.
     * @return True when handled by this editor.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Reserve space for the line gutter without changing document coordinates.
     * @return Logical gutter width.
     */
    [[nodiscard]] float GetTextGutterWidth() const noexcept override;

    /**
     * @brief Draw the gutter and account for visual wrapping and scroll position.
     * @param canvas Borrowed element-local destination.
     * @param viewport Text clipping area.
     * @param originY Vertical origin of the displayed document.
     */
    void PaintTextGutter(SkCanvas& canvas, const SkRect& viewport, float originY) override;

    /**
     * @brief Append plain or JSON-styled text without changing its offsets.
     * @param builder Borrowed paragraph builder.
     * @param text Borrowed UTF-16 display text.
     * @param style Base font and foreground style.
     */
    void AppendParagraphText(
        skia::textlayout::ParagraphBuilder& builder,
        const std::u16string&               text,
        const skia::textlayout::TextStyle&  style) const override;

private:

    /**
     * @brief Refresh the hard-line index only when the committed document changes.
     */
    void RefreshLines() const;

    /**
     * @brief Identify the logical line containing a committed offset.
     * @param offset UTF-16 code unit offset.
     * @return Zero-based logical line index.
     */
    [[nodiscard]] std::size_t LineAt(std::size_t offset) const;

    /**
     * @brief Apply a selection-aware indentation change as one undoable edit.
     * @param remove True to remove indentation.
     * @return True when the key is handled.
     */
    bool Indent(bool remove);

    /**
     * @brief Insert a new line with the leading whitespace from the current line.
     * @return True when the key is handled.
     */
    bool InsertNewline();

    /**
     * @brief Start of each logical line in the last indexed document.
     */
    mutable std::vector<std::size_t> line_starts_;

    /**
     * @brief Revision represented by the line index.
     */
    mutable std::uint64_t line_revision_ = 0;

    /**
     * @brief Number of spaces in one indentation stop.
     */
    std::size_t tab_width_ = 4;

    /**
     * @brief Whether Tab editing is enabled for this control.
     */
    bool tab_indents_ = true;

    /**
     * @brief True when JSON syntax colors are enabled.
     */
    bool highlight_json_ = false;

    /**
     * @brief Whether logical line numbers are visible.
     */
    bool show_line_numbers_ = true;

    /**
     * @brief Foreground for ordinary line numbers.
     */
    SkColor gutter_color_ = 0xff94a2b8;

    /**
     * @brief Surface behind the line numbers.
     */
    SkColor gutter_background_ = 0xff151d2a;

    /**
     * @brief Foreground of JSON strings.
     */
    SkColor string_color_ = 0xffaee3c1;

    /**
     * @brief Foreground of JSON numbers.
     */
    SkColor number_color_ = 0xffffcd91;

    /**
     * @brief Foreground of the JSON literals true, false and null.
     */
    SkColor literal_color_ = 0xffbdb4f8;
};

}

#endif
