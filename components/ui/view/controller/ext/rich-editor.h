/**
 * @file rich-editor.h
 * @brief Declares a native Skia rich-text editor with Delta interchange.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_EDITOR_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_EDITOR_H

#include "rich-document.h"
#include "rich-delta-edit.h"
#include "rich-strings.h"
#include "view/controller/basic/text-field.h"

#include <array>
#include <utility>

namespace XOS::UI {

/**
 * @brief Edits formatted text and raster attachments with the platform text-input session.
 */
class RichEditor final : public TextField {
public:

    /**
     * @brief Create an empty, wrapping rich text document.
     */
    RichEditor();

    /**
     * @brief Apply Delta or read-only properties and inherited text-field attributes.
     * @param name Attribute name.
     * @param value UTF-8 attribute value.
     * @return True when the property was applied.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Replace the document with an insert-only Delta compatible with RichText.
     * @param json UTF-8 Delta object or operations array.
     * @return True when the entire replacement was accepted.
     */
    [[nodiscard]] bool SetDelta(std::string_view json);

    /**
     * @brief Publish a complete document prepared independently of the window thread.
     * @param document Owned snapshot to install on the UI thread.
     * @return True when the view accepted the document.
     */
    [[nodiscard]] bool SetDocument(RichDocument document);

    /**
     * @brief Serialize the current text, styles and attachments as a document Delta.
     * @return UTF-8 Delta JSON with a terminal newline.
     */
    [[nodiscard]] std::string GetDelta() const;

    /**
     * @brief Serialize part of the document, preserving native formatting and attachments.
     * @param first Inclusive UTF-16 position.
     * @param count Number of UTF-16 units to serialize.
     * @return Fragment Delta, or an empty string for an invalid range.
     */
    [[nodiscard]] std::string GetDelta(std::size_t first, std::size_t count) const;

    /**
     * @brief Apply relative insert, delete and retain operations as one undo entry.
     * @param json Change Delta addressed to the current committed document.
     * @return True when every operation was valid and committed.
     */
    [[nodiscard]] bool UpdateDelta(std::string_view json);

    /**
     * @brief Replace a committed range with a styled Delta fragment.
     * @param first Inclusive UTF-16 position.
     * @param count Number of original UTF-16 units to replace.
     * @param json Insert-only Delta fragment.
     * @return True when the replacement was committed.
     */
    [[nodiscard]] bool
    ReplaceWithDelta(std::size_t first, std::size_t count, std::string_view json);

    /**
     * @brief Insert styled UTF-8 text at a committed position.
     * @param offset Insertion position in UTF-16 units.
     * @param text UTF-8 text to insert.
     * @param attributes Optional object of inline Delta attributes.
     * @return True when inserted as one native undo entry.
     */
    [[nodiscard]] bool
    InsertText(std::size_t offset, std::string_view text, const Common::Value& attributes = {});

    /**
     * @brief Delete a range without changing the surrounding styles.
     * @param first Start of the UTF-16 range.
     * @param count Number of units to remove.
     * @return True when the complete range was deleted.
     */
    [[nodiscard]] bool DeleteText(std::size_t first, std::size_t count);

    /**
     * @brief Apply inline formatting to an explicit range without moving the selection.
     * @param first Start of the UTF-16 range.
     * @param count Number of UTF-16 units in the range.
     * @param format Inline format.
     * @param value Replacement value. Null or false removes the attribute.
     * @return True when the range was updated.
     */
    [[nodiscard]] bool
    FormatText(std::size_t first, std::size_t count, RichFormat format, const Common::Value& value);

    /**
     * @brief Read the inline attributes shared by the current native selection.
     * @return Attribute object. Absent or mixed values are omitted.
     */
    [[nodiscard]] Common::Value GetFormats() const;

    /**
     * @brief Read the active committed selection.
     * @return Ascending UTF-16 offsets.
     */
    [[nodiscard]] std::pair<std::size_t, std::size_t> GetSelection() const;

    /**
     * @brief Set or clear one property on the selection or the next text typed.
     * @param format Rich document attribute.
     * @param value JSON value. Null or false removes the attribute.
     * @return True when the operation was accepted.
     */
    [[nodiscard]] bool Format(RichFormat format, const Common::Value& value);

    /**
     * @brief Set an explicit font size for the selection or for the next typed text.
     * @param size Positive logical pixel size up to 512, or empty to inherit the default.
     * @return True when the size setting was applied.
     */
    [[nodiscard]] bool SetSelectionFontSize(std::optional<float> size);

    /**
     * @brief Apply one paragraph attribute to all hard lines touched by the requested range.
     * @param first Start of the range in UTF-16 units.
     * @param count Number of UTF-16 units, zero for the line at the caret.
     * @param format Paragraph formatting property.
     * @param value Value, or null to remove the property.
     * @return True after committing an undoable paragraph edit.
     */
    [[nodiscard]] bool
    FormatLine(std::size_t first, std::size_t count, RichFormat format, const Common::Value& value);

    /**
     * @brief Toggle an inline boolean attribute at the current selection.
     * @param format Boolean rich document attribute.
     * @return True if the command was accepted.
     */
    [[nodiscard]] bool ToggleFormat(RichFormat format);

    /**
     * @brief Clear inline formatting on the selected text.
     * @return True when the selection was updated.
     */
    [[nodiscard]] bool RemoveFormat();

    /**
     * @brief Insert an embedded object at the lower selection endpoint.
     * @param object Single-key Delta object, such as an image data URL.
     * @return True when inserted through the native undo transaction path.
     */
    [[nodiscard]] bool InsertEmbed(const Common::Value& object);

    /**
     * @brief Insert an encoded raster image as one editable attachment.
     * @param dataUrl Image data URL to store in the Delta.
     * @return True when committed as a single undo operation.
     */
    [[nodiscard]] bool InsertImage(std::string_view dataUrl);

    /**
     * @brief Enable selection and copying while preventing interactive edits.
     * @param readOnly True to reject editing and native composition.
     */
    void SetReadOnly(bool readOnly) noexcept;

    /**
     * @brief Check whether editing actions are currently read-only.
     * @return True when interactive modifications are blocked.
     */
    [[nodiscard]] bool IsReadOnly() const noexcept;

    /**
     * @brief Look up a link at a committed document position.
     * @param offset UTF-16 offset of a character.
     * @return Owned destination, or no link at the position.
     */
    [[nodiscard]] std::optional<std::string> GetLink(std::size_t offset) const;

private:

    /**
     * @brief Accept formatting shortcuts before the native text command dispatcher.
     * @param event Physical key and modifiers.
     * @return True when an editor shortcut was consumed.
     */
    bool OnKeyInput(const KeyEvent& event) override;

    /**
     * @brief Publish selection changes after the unified editing engine updates its endpoints.
     */
    void OnEditorSelectionChanged() override;

    /**
     * @brief Publish compact Delta changes from native or programmatic edits.
     * @param first Start of the change in UTF-16 units.
     * @param erased Number of removed units.
     * @param inserted Number of new units.
     */
    void OnEditorTextChanged(std::size_t first, std::size_t erased, std::size_t inserted) override;

    /**
     * @brief Route native editing, caret movement and input-method composition.
     * @param event Native text input event.
     * @return True when handled by the rich editor.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Append styled graphemes with the same UTF-16 coordinates as the input engine.
     * @param builder Paragraph builder.
     * @param text Displayed text of the current block.
     * @param defaults Default text style.
     * @param context Formatter cache context.
     * @param first Start of the block in the display document.
     */
    void AppendEditorText(
        skia::textlayout::ParagraphBuilder& builder,
        const std::u16string&               text,
        const skia::textlayout::TextStyle&  defaults,
        std::u16string_view                 context,
        std::size_t                         first) const override;

    /**
     * @brief Paint inline raster attachments inside the visible editor block.
     * @param canvas Clipped viewport.
     * @param paragraph Laid-out text block.
     * @param first Inclusive UTF-16 display position.
     * @param last Exclusive UTF-16 display position.
     * @param origin Block origin in local logical pixels.
     */
    void PaintEditorAttachments(
        SkCanvas&                    canvas,
        skia::textlayout::Paragraph& paragraph,
        std::size_t                  first,
        std::size_t                  last,
        SkPoint                      origin) override;

    /**
     * @brief Determine whether paragraph formats require independent hard-line shaping.
     * @return True when the document contains native paragraph styles.
     */
    [[nodiscard]] bool UsesHardLineLayout() const noexcept override;

    /**
     * @brief Configure native Skia styling for a paragraph in the document.
     * @param style Mutable Skia settings.
     * @param source Committed UTF-16 start of the paragraph.
     * @return Leading indent in logical pixels.
     */
    [[nodiscard]] float ConfigureEditorParagraph(
        skia::textlayout::ParagraphStyle& style,
        std::size_t                       source) const override;

    /**
     * @brief Read the style of a hard line through its ending unit.
     * @param source Beginning of the line in committed UTF-16 offsets.
     * @return Shared style or null for inherited defaults.
     */
    [[nodiscard]] std::shared_ptr<const Detail::RichDeltaStyle> FindLineStyle(
        std::size_t source) const;

    /**
     * @brief Read the one-based list number for a hard line.
     * @param source Beginning of the current line.
     * @return Number within the contiguous ordered list.
     */
    [[nodiscard]] std::size_t GetListOrdinal(std::size_t source) const;

    /**
     * @brief Distinguish equally spelled blocks with different formatting.
     * @param source Start of the block in the indexed source.
     * @param first Start in the displayed document, accounting for preedit.
     * @param last Exclusive end in the displayed document.
     * @return Borrowed key containing the exact formatting of this block.
     */
    [[nodiscard]] std::u16string_view
    GetEditorShapeContext(std::size_t source, std::size_t first, std::size_t last) const override;

    /**
     * @brief Preserve styles and attachments in the native undo transaction.
     * @param first Inclusive UTF-16 offset.
     * @param count Number of units to retain.
     * @return Callback restoring the captured formatting.
     */
    [[nodiscard]] std::function<void()> CaptureEditPresentation(
        std::size_t first,
        std::size_t count) override;

    /**
     * @brief Move formatted ranges after a committed insertion or deletion.
     * @param offset Start of the affected range.
     * @param erased Previous UTF-16 length.
     * @param inserted New UTF-16 length.
     * @param revision Committed document generation.
     */
    void OnCommittedTextSpliced(
        std::size_t   offset,
        std::size_t   erased,
        std::size_t   inserted,
        std::uint64_t revision) noexcept override;

    /**
     * @brief Clear formatting when plain text replaces the document.
     */
    void OnCommittedTextReset() noexcept override;

    /**
     * @brief Look up the style at a position, then locate its next boundary.
     * @param position Committed UTF-16 offset.
     * @param limit Upper bound for the returned interval.
     * @return Shared style and exclusive end of its range.
     */
    [[nodiscard]] std::pair<std::shared_ptr<const Detail::RichDeltaStyle>, std::size_t> StyleAt(
        std::size_t position,
        std::size_t limit) const;

    /**
     * @brief Look up the style of a displayed position, adjusting for IME preedit.
     * @param position Displayed UTF-16 offset.
     * @param limit Upper bound of the current block.
     * @param state Text-input selection and marked range.
     * @return Shared style and exclusive display boundary.
     */
    [[nodiscard]] std::pair<std::shared_ptr<const Detail::RichDeltaStyle>, std::size_t>
    DisplayStyleAt(std::size_t position, std::size_t limit, const TextInputState& state) const;

    /**
     * @brief Keep styled ranges in order while replacing an interval.
     * @param first Start of the old interval.
     * @param erased Number of old UTF-16 units.
     * @param inserted Number of new UTF-16 units.
     * @param replacement Absolute styled ranges for the inserted units.
     */
    void SpliceStyles(
        std::size_t                            first,
        std::size_t                            erased,
        std::size_t                            inserted,
        std::span<const Detail::RichDeltaSpan> replacement);

    /**
     * @brief Disjoint committed ranges that have explicit formatting.
     */
    std::vector<Detail::RichDeltaSpan> spans_;

    /**
     * @brief Explicit typing style active at the insertion offset.
     */
    std::shared_ptr<const Detail::RichDeltaStyle> typing_style_;

    /**
     * @brief Next insertion position to which the explicit typing style applies.
     */
    std::optional<std::size_t> typing_offset_;

    /**
     * @brief Raster or other embed staged for the next native edit transaction.
     */
    std::shared_ptr<const Detail::RichDeltaStyle> pending_embed_;

    /**
     * @brief Publish a planned text and style splice as one native history transaction.
     * @param edit Bounded document replacement with absolute style positions.
     * @param selection Optional selection after applying the edit.
     * @return True when the transaction was applied.
     */
    [[nodiscard]] bool ApplyRichEdit(
        const Detail::RichDeltaEdit&                       edit,
        std::optional<std::pair<std::size_t, std::size_t>> selection = {});

    /**
     * @brief Apply or remove one inline style in the current selection.
     * @param name Attribute to change, or empty to clear all inline attributes.
     * @param value Replacement value.
     * @return True if the command was accepted.
     */
    [[nodiscard]] bool ApplyFormat(std::string_view name, const Common::Value& value);

    /**
     * @brief Commit an inline format change over an explicit native range.
     * @param first UTF-16 start of the range.
     * @param last Exclusive UTF-16 end.
     * @param name Format key, empty to clear formatting.
     * @param value New formatting setting.
     * @return True when the selected style update was accepted.
     */
    [[nodiscard]] bool ApplyInlineFormat(
        std::size_t          first,
        std::size_t          last,
        std::string_view     name,
        const Common::Value& value);

    /**
     * @brief Publish a format transaction without materializing the whole Delta.
     */
    void EmitFormatChanged();

    /**
     * @brief Most recent selection published to event subscribers.
     */
    std::pair<std::size_t, std::size_t> reported_selection_{};

    /**
     * @brief Count of supported inline images in the style index.
     */
    std::size_t image_count_ = 0;

    /**
     * @brief Count of intervals containing explicit paragraph styles.
     */
    std::size_t line_style_count_ = 0;

    /**
     * @brief Ordered item numbers indexed by committed paragraph starts.
     */
    mutable std::vector<std::pair<std::size_t, std::size_t>> ordered_lines_;

    /**
     * @brief Generation represented by the numbering index.
     */
    mutable std::uint64_t ordered_generation_ = 0;

    /**
     * @brief Generation of the styled intervals or next typing style.
     */
    std::uint64_t formatting_generation_ = 0;

    /**
     * @brief Exact inputs of the most recently computed display shape key.
     */
    mutable std::array<std::uint64_t, 7> key_context_{};

    /**
     * @brief Borrowed by layout until it copies the exact styled block key.
     */
    mutable std::u16string cache_key_;

    /**
     * @brief True when text can be selected but editing commands are disabled.
     */
    bool read_only_ = false;
};

}

#endif
