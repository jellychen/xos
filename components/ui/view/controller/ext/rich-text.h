/**
 * @file rich-text.h
 * @brief Declares a read-only, selectable rich text and inline image view.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_TEXT_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_TEXT_H

#include "rich-document.h"
#include "rich-text-layout.h"
#include "rich-text-run.h"
#include "../../base/element.h"

namespace skia::textlayout {
enum class TextAlign;
}

namespace XOS::UI {
namespace Detail {
struct TextAppearance;
struct RichTextLayoutRequest;
}

/**
 * @brief Shapes styled UTF-8 spans and inline images as one selectable document.
 * @details Use from the UI thread. The view wraps to its Yoga content width.
 */
class RichText : public Element {
public:

    /**
     * @brief Create an empty selectable text view.
     */
    RichText();

    /**
     * @brief Release the document and cached shaping resources.
     */
    ~RichText() override;

    /**
     * @brief Apply standalone text, default typography, selection or inherited view attributes.
     * @param name Declarative property.
     * @param value Property value.
     * @return True when recognized and valid.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Change the inherited font size of the displayed document.
     * @param size Positive logical pixel size.
     * @return True when the setting is valid.
     */
    [[nodiscard]] bool SetFontSize(float size) noexcept;

    /**
     * @brief Replace the document and clear the selection.
     * @param runs Owned styled content, with shared ownership of its images.
     * @return True when valid UTF-8 and dimensions were installed.
     */
    [[nodiscard]] bool SetRuns(std::vector<RichTextRun> runs);

    /**
     * @brief Update an interval without copying or comparing the rest of the document.
     * @param first Index of the first replaced run.
     * @param count Number of old runs to remove.
     * @param replacement Owned runs to insert. Empty removes the requested run interval.
     * @return True when the replacement was applied and the existing selection was rebased.
     */
    [[nodiscard]] bool
    ReplaceRuns(std::size_t first, std::size_t count, std::vector<RichTextRun> replacement);

    /**
     * @brief Display the native editor's document Delta.
     * @param json Insert-only UTF-8 Delta with inline styles and embeds.
     * @return True if the document was accepted.
     */
    [[nodiscard]] bool SetDelta(std::string_view json);

    /**
     * @brief Publish a complete document prepared independently of the window thread.
     * @param document Owned snapshot to install on the UI thread.
     * @return True when the view accepted the document.
     */
    [[nodiscard]] bool SetDocument(RichDocument document);

    /**
     * @brief Read the underlying selection coordinate space.
     * @return Borrowed UTF-16 document, with one U+FFFC per image, until document replacement.
     */
    [[nodiscard]] std::u16string_view GetText() const noexcept;

    /**
     * @brief Enable range selection and copying by pointer, keyboard or API.
     * @param selectable True to allow selection, false to clear and disable it.
     */
    void SetSelectable(bool selectable);

    /**
     * @brief Check whether the document supports selection and copying.
     * @return True when selection is enabled.
     */
    [[nodiscard]] bool IsSelectable() const noexcept;

    /**
     * @brief Change selection and emit a bubbling selection-changed event when it changes.
     * @param anchor UTF-16 anchor, clamped to a grapheme boundary.
     * @param caret UTF-16 endpoint, clamped to a grapheme boundary.
     */
    void SetSelection(std::size_t anchor, std::size_t caret);

    /**
     * @brief Read the selected half-open range in document order.
     * @return Ascending UTF-16 offsets into GetText().
     */
    [[nodiscard]] std::pair<std::size_t, std::size_t> GetSelection() const noexcept;

    /**
     * @brief Export the selection as plain text, substituting alternate text for inline images.
     * @return Owned UTF-8 selection, empty when nothing is selected.
     */
    [[nodiscard]] std::string GetSelectedText() const;

    /**
     * @brief Get the hyperlink attached to a displayed UTF-16 position.
     * @param offset Position within a visible run.
     * @return Link destination, or no value when the position is not linked.
     */
    [[nodiscard]] std::optional<std::string> GetLink(std::size_t offset) const;

    /**
     * @brief Copy through the owning window's clipboard path.
     * @return True if the focused view handled the command.
     */
    bool CopySelection();

protected:

    /**
     * @brief Snapshot the width and typography needed to shape a worker-prepared document.
     * @return Current native paragraph inputs.
     */
    [[nodiscard]] virtual Detail::RichTextLayoutRequest GetLayoutRequest() const;

    /**
     * @brief Install display runs and optionally adopt their matching prepared shaping.
     * @param runs Owned source runs.
     * @param prepared Layout built for exactly these runs and current typography.
     * @param preserveSelection Keep the caret and selection when the displayed text is unchanged.
     * @return True on success.
     */
    [[nodiscard]] bool InstallRuns(
        std::vector<RichTextRun>                runs,
        std::unique_ptr<Detail::RichTextLayout> prepared,
        bool                                    preserveSelection = false);

    /**
     * @brief Invalidate shaping and dependent layout after a typography change.
     */
    void ResetLayout() noexcept;

private:

    /**
     * @brief Associate an inline image with its UTF-16 offset for clipboard export.
     */
    struct InlineImage {
        /**
         * @brief Placeholder offset in the document.
         */
        std::size_t offset_;

        /**
         * @brief Index in the source runs.
         */
        std::size_t run_;
    };

    /**
     * @brief Measure a document at the given Yoga content width.
     * @param width Optional wrap width in logical pixels.
     * @return Intrinsic dimensions for Yoga.
     */
    [[nodiscard]] SkSize MeasureContentForWidth(std::optional<float> width) const override;

    /**
     * @brief Paint the shaped text, visible images and selection.
     * @param canvas Borrowed view-local canvas.
     * @param bounds Full element box in local coordinates.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Extend a selection using native pointer capture.
     * @param event Event in view-local coordinates.
     * @return True for the captured selection gesture.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Show Copy and Select All through the shared menu implementation.
     * @param position Menu anchor in view-local coordinates.
     * @return True if the menu opened.
     */
    bool OnContextMenu(SkPoint position) override;

    /**
     * @brief Enable focus traversal only for selectable text.
     * @return True when selection is enabled and the document has content.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override;

    /**
     * @brief Use a text cursor over selectable content.
     * @return Preferred cursor.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKind() const noexcept override;

    /**
     * @brief Distinguish a clickable link from the selectable text around it.
     * @param position Pointer in local logical pixels.
     * @param captured True while a selection gesture owns the pointer.
     * @return Hand for a subscribed link and I-beam for selection.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKindAt(SkPoint position, bool captured)
        const noexcept override;

    /**
     * @brief Stop any selection gesture on focus loss.
     * @param focused True when focus was acquired.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Handle native Select All and Escape commands for the read-only document.
     * @param event Portable native input.
     * @return True if the selection command was consumed.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Return the clipboard selection independently of native text input state.
     * @return UTF-16 clipboard text, or no value if selection is disabled.
     */
    [[nodiscard]] std::optional<std::u16string> ReadOnlyClipboardSelection() const override;

    /**
     * @brief Provide the document as read-only text to native accessibility clients.
     * @return The non-editable label role.
     */
    [[nodiscard]] AccessibilityRole GetAccessibilityRole() const noexcept override;

    /**
     * @brief Provide accessible text with image descriptions.
     * @param node Output snapshot.
     */
    void DescribeAccessibility(AccessibilityNode& node) const override;

    /**
     * @brief Shape once per document, then reflow when the width changes.
     * @param width Logical paragraph width.
     * @return Measured dimensions of the prepared content.
     */
    [[nodiscard]] SkSize EnsureLayout(float width) const;

    /**
     * @brief Resolve a mouse position to a Unicode insertion boundary.
     * @param position Local pointer position.
     * @return UTF-16 offset in the current document.
     */
    [[nodiscard]] std::size_t HitIndex(SkPoint position) const;

    /**
     * @brief Resolve a link directly under the pointer without allocating a copy.
     * @param position Pointer in local logical pixels.
     * @return Borrowed destination or an empty view.
     */
    [[nodiscard]] std::string_view HitLink(SkPoint position) const noexcept;

    /**
     * @brief Clamp an offset to the surrounding grapheme boundaries.
     * @param offset Requested UTF-16 position.
     * @param forward True to round up, false to round down.
     * @return Valid UTF-16 offset.
     */
    [[nodiscard]] std::size_t AlignOffset(std::size_t offset, bool forward) const;

    /**
     * @brief Convert a document range to UTF-16 plain text with image descriptions.
     * @param first Inclusive UTF-16 start.
     * @param last Exclusive UTF-16 end.
     * @return Owned text suitable for clipboard or accessibility.
     */
    [[nodiscard]] std::u16string ReadPlainText(std::size_t first, std::size_t last) const;

    /**
     * @brief Notify subscribers and invalidate the changed selection.
     */
    void NotifySelectionChanged();

    /**
     * @brief Original content runs in document order.
     */
    std::vector<RichTextRun> runs_;

    /**
     * @brief Current UTF-8 layout size, counting each image as one replacement character.
     */
    std::size_t document_bytes_ = 0;

    /**
     * @brief Shaped document's UTF-16 selection coordinate space.
     */
    std::u16string text_;

    /**
     * @brief Exclusive UTF-16 end of each styled run, including empty runs.
     */
    std::vector<std::size_t> run_ends_;

    /**
     * @brief Image descriptions indexed by logical offset for clipboard and accessibility.
     */
    std::vector<InlineImage> images_;

    /**
     * @brief Lazily indexed Unicode grapheme boundaries, including document end.
     */
    mutable std::vector<std::size_t> grapheme_breaks_;

    /**
     * @brief Shaping, wrap metrics and viewport queries for the current document.
     */
    mutable Detail::RichTextLayout layout_;

    /**
     * @brief Writing direction used to build the retained paragraph.
     */
    mutable YGDirection layout_direction_ = YGDirectionInherit;

    /**
     * @brief Optional view-level font family, weight and slant.
     */
    std::unique_ptr<Detail::TextAppearance> appearance_;

    /**
     * @brief Paragraph alignment in its Yoga content rectangle.
     */
    skia::textlayout::TextAlign alignment_;

    /**
     * @brief Logical size inherited by text runs without a size override.
     */
    float font_size_ = 13;

    /**
     * @brief Default glyph color for inheriting spans.
     */
    SkColor text_color_ = SkColorSetRGB(28, 31, 38);

    /**
     * @brief Selection overlay shared by text and inline images.
     */
    SkColor selection_color_ = SkColorSetARGB(70, 65, 120, 230);

    /**
     * @brief Fixed endpoint of the current selection in UTF-16 code units.
     */
    std::size_t anchor_ = 0;

    /**
     * @brief Moving endpoint of the current selection in UTF-16 code units.
     */
    std::size_t caret_ = 0;

    /**
     * @brief Whether the document accepts selection and clipboard input.
     */
    bool selectable_ = true;

    /**
     * @brief Whether a primary-button selection gesture is active.
     */
    bool dragging_ = false;
};

}

#endif
