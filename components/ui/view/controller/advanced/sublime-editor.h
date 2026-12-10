/**
 * @file sublime-editor.h
 * @brief Declares a multiline source editor built on the native text input control.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_SUBLIME_EDITOR_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_SUBLIME_EDITOR_H

#include "cpp-syntax.h"
#include "view/controller/basic/text-field.h"

#include <map>

namespace XOS::UI {

/**
 * @brief Source editor with a line gutter, syntax styling, search and indentation.
 */
class SublimeEditor : public TextField {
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
     * @brief Show or hide logical line numbers and reflow to the available width.
     * @param visible True to reserve space for the gutter.
     */
    void SetLineNumbersVisible(bool visible) noexcept;

    /**
     * @brief Query whether the editor shows a line-number gutter.
     * @return True when line numbers are enabled.
     */
    [[nodiscard]] bool AreLineNumbersVisible() const noexcept;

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
     * @brief Append plain or highlighted text while preserving UTF-16 positions.
     * @param builder Borrowed paragraph builder.
     * @param text Borrowed UTF-16 display text.
     * @param style Base font and foreground style.
     * @param context Borrowed lexical state carried from earlier C++ source.
     */
    void AppendParagraphText(
        skia::textlayout::ParagraphBuilder& builder,
        const std::u16string&               text,
        const skia::textlayout::TextStyle&  style,
        std::u16string_view                 context) const override;

    /**
     * @brief Determine cross-block C++ highlighting state in the committed document.
     * @param offset Start of the block in UTF-16 code units.
     * @return Closing delimiter borrowed until the syntax index is refreshed.
     */
    [[nodiscard]] std::u16string_view GetParagraphContext(std::size_t offset) const override;

    /**
     * @brief Update hard-line and syntax indexes around a committed edit.
     * @param offset Start of the replacement in UTF-16 code units.
     * @param erased Number of old code units removed.
     * @param inserted Number of new code units inserted.
     * @param revision Revision after the replacement.
     */
    void OnCommittedTextSpliced(
        std::size_t   offset,
        std::size_t   erased,
        std::size_t   inserted,
        std::uint64_t revision) noexcept override;

private:

    friend class SublimeEditorTheme;

    /**
     * @brief Validate a single source identifier used in keyword color rules.
     * @param word Borrowed UTF-16 identifier.
     * @return True if it can match a complete keyword.
     */
    [[nodiscard]] static bool IsSyntaxKeyword(std::u16string_view word) noexcept;

    /**
     * @brief Active syntax highlighting mode.
     */
    enum class Language {
        /**
         * @brief Draw all text using the standard foreground.
         */
        PLAIN,
        /**
         * @brief Color JSON strings, numbers and literals.
         */
        JSON,
        /**
         * @brief Color C++ source using the configurable Monokai roles.
         */
        CPP,
        /**
         * @brief Color source using externally supplied lexical rules.
         */
        CUSTOM,
    };

    /**
     * @brief Apply a declarative custom lexer rule or keyword color override.
     * @param name Attribute beginning with syntax-, or keyword-colors.
     * @param value UTF-8 configuration.
     * @return True when the attribute is valid and applied.
     */
    bool SetSyntaxAttribute(std::string_view name, std::string_view value);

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
     * @brief Language used by the visible text formatter.
     */
    Language language_ = Language::PLAIN;

    /**
     * @brief Sorted, case-sensitive keyword list for custom source.
     */
    std::vector<std::u16string> syntax_keywords_;

    /**
     * @brief Sorted names highlighted as types in custom source.
     */
    std::vector<std::u16string> syntax_types_;

    /**
     * @brief Sorted names highlighted as literal values in custom source.
     */
    std::vector<std::u16string> syntax_literals_;

    /**
     * @brief Prefixes that start trailing comments in custom source.
     */
    std::vector<std::u16string> syntax_line_comments_;

    /**
     * @brief Quote characters that delimit single-line strings in custom source.
     */
    std::u16string syntax_quotes_ = u"\"'";

    /**
     * @brief Whether to highlight ordinary identifiers followed by a parenthesis.
     */
    bool syntax_functions_ = false;

    /**
     * @brief Exact keyword colors that override the shared keyword foreground.
     */
    std::map<std::u16string, SkColor, std::less<>> keyword_colors_;

    /**
     * @brief Committed revision represented by the C++ continuation index, if built.
     */
    mutable std::optional<std::uint64_t> syntax_revision_;

    /**
     * @brief Comments and literals carrying formatting state across hard lines.
     */
    mutable std::vector<Detail::CppContinuation> cpp_continuations_;

    /**
     * @brief Whether logical line numbers are visible.
     */
    bool show_line_numbers_ = true;

    /**
     * @brief Foreground for ordinary line numbers.
     */
    SkColor gutter_color_{};

    /**
     * @brief Surface behind the line numbers.
     */
    SkColor gutter_background_{};

    /**
     * @brief Foreground of keywords and C++ preprocessing directives.
     */
    SkColor keyword_color_{};

    /**
     * @brief Foreground of type names.
     */
    SkColor type_color_{};

    /**
     * @brief Foreground of function names.
     */
    SkColor function_color_{};

    /**
     * @brief Foreground of comments.
     */
    SkColor comment_color_{};

    /**
     * @brief Foreground of string and C++ character literals.
     */
    SkColor string_color_{};

    /**
     * @brief Foreground of numeric literals.
     */
    SkColor number_color_{};

    /**
     * @brief Foreground of named literals in JSON and custom source.
     */
    SkColor literal_color_{};
};

}

#endif
