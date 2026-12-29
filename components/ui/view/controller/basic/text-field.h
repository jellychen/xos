/**
 * @file text-field.h
 * @brief Declares a Skia editor supporting multiline, numeric and password input.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_TEXT_FIELD_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_TEXT_FIELD_H

#include "text-edit-state.h"
#include "../../../renderer/text/text-paragraph.h"
#include "../../base/element.h"
#include "../container/scroll-motion.h"

#include <array>
#include <cstdint>
#include <deque>
#include <vector>

class SkTypeface;

namespace skia::textlayout {
class ParagraphBuilder;
struct ParagraphStyle;
class TextStyle;
}

namespace XOS::UI {

namespace Detail {
class TextBlockLayout;
class TextWordNavigation;
struct TextAppearance;
struct TextFieldGeometry;
}

/**
 * @brief Provides portable editing, selection, composition and rendering for desktop text input.
 */
class TextField : public Element {
public:

    /**
     * @brief Chooses text validation and the native input purpose.
     */
    enum class InputType {
        /**
         * @brief Ordinary Unicode text.
         */
        TEXT,

        /**
         * @brief Signed ASCII decimal input.
         */
        NUMBER,

        /**
         * @brief Masked Unicode input with private surrounding text.
         */
        PASSWORD,

        /**
         * @brief Signed ASCII integer input.
         */
        INTEGER,
    };

    /**
     * @brief Create an empty single-line text field.
     */
    TextField();

    /**
     * @brief Release cached paragraph layout and edit history.
     */
    ~TextField() override;

    /**
     * @brief Set text, placeholder, input-type, multiline, max-length or visual attributes.
     * @param name Declarative property name.
     * @param value Property token.
     * @return True when the property was accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Replace committed text. An identical value preserves selection, composition and
     * history.
     * @param text Valid UTF-8 compatible with the configured mode.
     * @return True on success, false if mode constraints reject the value.
     */
    [[nodiscard]] bool SetText(std::string_view text);

    /**
     * @brief Read the current committed text. This includes real contents in password mode.
     * @return Owned UTF-8 string.
     */
    [[nodiscard]] std::string GetText() const;

    /**
     * @brief Change the kind of input and validate the existing content.
     * @param type Text, number or password mode.
     * @return True if the existing value is already valid for the requested mode.
     */
    [[nodiscard]] bool SetInputType(InputType type);

    /**
     * @brief Allow or disallow line breaks and wrapping.
     * @param multiline True for multiline editing.
     * @return True when the setting is compatible with the current text and input type.
     */
    [[nodiscard]] bool SetMultiline(bool multiline);

    /**
     * @brief Enable damped wheel movement and accept native trackpad momentum.
     * @param enabled True to animate discrete wheel input and honor device momentum.
     */
    void SetSmoothScrolling(bool enabled) noexcept;

    /**
     * @brief Set the default size of text without an explicit style override.
     * @param size Positive font size in logical pixels, up to 512.
     * @return True when the size was accepted.
     */
    [[nodiscard]] bool SetFontSize(float size) noexcept;

    /**
     * @brief Use a physical face for single-line text. Null restores theme resolution.
     * @param face Face for single line font.
     * @param centered Centered for single line font.
     */
    void SetSingleLineFont(sk_sp<SkTypeface> face, bool centered = false);

    /**
     * @brief Set the insertion bar width, independently of the display scale.
     * @param width Positive logical pixel width.
     * @return True when the setting is valid.
     */
    [[nodiscard]] bool SetCaretWidth(float width) noexcept;

    /**
     * @brief Read the configured insertion bar width.
     * @return Width in logical pixels.
     */
    [[nodiscard]] float GetCaretWidth() const noexcept;

    /**
     * @brief Set a selection using committed text indices.
     * @param anchor Selection start in UTF-16 code units.
     * @param caret Moving endpoint in UTF-16 code units.
     */
    void SetSelection(std::size_t anchor, std::size_t caret);

    /**
     * @brief Read the input type.
     * @return The current input type.
     */
    [[nodiscard]] InputType GetInputType() const noexcept {
        return input_type_;
    }

    /**
     * @brief Read the selection anchor.
     * @return The current selection anchor.
     */
    [[nodiscard]] std::size_t GetSelectionAnchor() const noexcept {
        return edit_.anchor_;
    }

    /**
     * @brief Read the selection caret.
     * @return The current selection caret.
     */
    [[nodiscard]] std::size_t GetSelectionCaret() const noexcept {
        return edit_.caret_;
    }

    /**
     * @brief Observe committed edits.
     * @param handler Receives the current field and can read the value through GetText.
     */
    void SetOnTextChanged(std::function<void(TextField&)> handler);

    /**
     * @brief Check whether the native IME has uncommitted marked text.
     * @return True while an active composition has marked content.
     */
    [[nodiscard]] bool HasMarkedText() const noexcept;

protected:

    /**
     * @brief Identify this control to a native accessibility client.
     * @return The role matching this control's interaction.
     */
    [[nodiscard]] AccessibilityRole GetAccessibilityRole() const noexcept override;

    /**
     * @brief Supply this control's current accessible text or state.
     * @param node Snapshot receiving the control's public properties.
     */
    void DescribeAccessibility(AccessibilityNode& node) const override;

    /**
     * @brief Read only the requested part of the committed editor value.
     * @param first First UTF-16 code unit to read.
     * @param count UTF-16 length of the span.
     * @return Owned UTF-16 characters, or no value for private or invalid ranges.
     */
    [[nodiscard]] std::optional<std::u16string> ReadAccessibilityText(
        std::size_t first,
        std::size_t count) const override;

    /**
     * @brief Locate the visible bounds of a public committed text span.
     * @param first First UTF-16 code unit in the range.
     * @param count UTF-16 length, or zero to locate an insertion point.
     * @return Editor-local bounds, or no value for a private, invalid or offscreen range.
     */
    [[nodiscard]] std::optional<SkRect> ReadAccessibilityTextBounds(
        std::size_t first,
        std::size_t count) const override;

    /**
     * @brief Locate a wrapped line using the current editor width and display text.
     * @param query Whether to resolve a line number or a UTF-16 offset.
     * @param position Zero-based value for the requested query.
     * @return Visual line with its committed UTF-16 range, when public and available.
     */
    [[nodiscard]] std::optional<AccessibilityTextLine> ReadAccessibilityTextLine(
        AccessibilityTextLineQuery query,
        std::size_t                position) const override;

    /**
     * @brief Change selection through the same path as ordinary editor navigation.
     * @param first First UTF-16 code unit in the requested selection.
     * @param count UTF-16 selection length.
     * @return True for a valid public selection.
     */
    bool SetAccessibilityTextSelection(std::size_t first, std::size_t count) override;

    /**
     * @brief Show the system text insertion pointer over this editor.
     * @return TEXT cursor.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKind() const noexcept override;

    /**
     * @brief Show an arrow over the scrollbar and during a captured thumb drag.
     * @param position Pointer in editor-local coordinates.
     * @param captured True when querying the captured gesture.
     * @return Default cursor for the active region or gesture.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKindAt(SkPoint position, bool captured)
        const noexcept override;

    /**
     * @brief Accept focus through Tab or the pointer.
     * @return True for a text input control.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override;

    /**
     * @brief Update focus styling and clear stale composition on focus loss.
     * @param focused True while receiving keyboard input.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Supply alternate display text outside an editing session.
     * @param text Presentation-only UTF-8 text. Empty restores the underlying value.
     */
    void SetInactiveCaption(std::string_view text);

    /**
     * @brief Track a selection gesture.
     * @param event Pointer event in view-local coordinates.
     * @return True if the editor consumed it.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Open the shared edit menu at a field-local pointer position.
     * @param position Editor-local logical coordinates.
     * @return True when the menu opened.
     */
    bool OnContextMenu(SkPoint position) override;

    /**
     * @brief Stop viewport motion without changing selection or composition.
     */
    void OnScrollCancelled() noexcept override;

    /**
     * @brief Apply native editing actions and input method state.
     * @param event Text event with UTF-16 offsets.
     * @return True if the field consumed the event.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Return native editable context and current caret geometry in the resolved bounds.
     * @return Editor snapshot with sensitive text withheld in password mode.
     */
    [[nodiscard]] TextInputState GetTextInputState() const override;

    /**
     * @brief Return selection metadata with optional text and local candidate geometry.
     * @param query Requested text and candidate geometry.
     * @return Current editor context with private data withheld.
     */
    [[nodiscard]] TextInputState QueryTextInputState(TextInputQuery query) const override;

    /**
     * @brief Supply default logical editor dimensions to Yoga.
     * @return Natural editor size.
     */
    [[nodiscard]] SkSize MeasureContent() const noexcept override;

    /**
     * @brief Update caret visibility and schedule its next blink if needed.
     * @param timestamp Monotonic frame time.
     * @return False because the caret requests a paint only at each phase change.
     */
    bool OnFrame(Window::Clock::time_point timestamp) override;

    /**
     * @brief Paint the selection, marked text, paragraph and caret.
     * @param canvas Borrowed Skia canvas.
     * @param bounds Element-local bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Reserve leading space for a derived editor's gutter.
     * @return Logical width of the gutter, excluding the standard text inset.
     */
    [[nodiscard]] virtual float GetTextGutterWidth() const noexcept;

    /**
     * @brief Draw an editor gutter using the same scroll origin as its text.
     * @param canvas Borrowed element-local canvas before clipping text.
     * @param viewport Current text viewport in local coordinates.
     * @param originY Current document origin in local coordinates.
     */
    virtual void PaintTextGutter(SkCanvas& canvas, const SkRect& viewport, float originY);

    /**
     * @brief Visit only visual lines that intersect the editor viewport.
     * @param viewport Current text viewport in local coordinates.
     * @param originY Document origin used for this frame.
     * @param visit Callback receiving a committed UTF-16 offset and local baseline.
     */
    void VisitVisibleTextLines(
        const SkRect&                                  viewport,
        float                                          originY,
        const std::function<void(std::size_t, float)>& visit);

    /**
     * @brief Append a text span, optionally adding presentation-only Skia styles.
     * @param builder Borrowed builder for the current paragraph or block.
     * @param text Display text whose code-unit indices must remain unchanged.
     * @param style Base style used for unstyled text.
     * @param context Borrowed lexical state inherited from preceding source text.
     */
    virtual void AppendParagraphText(
        skia::textlayout::ParagraphBuilder& builder,
        const std::u16string&               text,
        const skia::textlayout::TextStyle&  style,
        std::u16string_view                 context) const;

    /**
     * @brief Append the text of a laid-out range, including inline attachments.
     * @param builder Borrowed paragraph builder.
     * @param text Displayed text of this block.
     * @param style Default block text style.
     * @param context Formatter state at the block boundary.
     * @param first Start in the display document in UTF-16 units.
     */
    virtual void AppendEditorText(
        skia::textlayout::ParagraphBuilder& builder,
        const std::u16string&               text,
        const skia::textlayout::TextStyle&  style,
        std::u16string_view                 context,
        std::size_t                         first) const;

    /**
     * @brief Paint editor-specific attachments behind the selection overlay and shaped text.
     * @param canvas Clipped viewport canvas.
     * @param paragraph Shaped text of the current block.
     * @param first Inclusive UTF-16 display offset.
     * @param last Exclusive UTF-16 display offset.
     * @param origin Block origin on the local canvas.
     */
    virtual void PaintEditorAttachments(
        SkCanvas&                    canvas,
        skia::textlayout::Paragraph& paragraph,
        std::size_t                  first,
        std::size_t                  last,
        SkPoint                      origin);

    /**
     * @brief Capture the presentation of a text range for the unified undo history.
     * @param first First committed UTF-16 unit to retain.
     * @param count Number of committed units to retain.
     * @return Callback that restores the range after the corresponding text is restored.
     */
    [[nodiscard]] virtual std::function<void()> CaptureEditPresentation(
        std::size_t first,
        std::size_t count);

    /**
     * @brief Record a format-only operation using the same undo stack as text edits.
     * @param first First affected committed UTF-16 unit.
     * @param count Number of units whose formatting will change.
     */
    void RecordPresentationEdit(std::size_t first, std::size_t count);

    /**
     * @brief Clear derived formatting when the application replaces the document.
     */
    virtual void OnCommittedTextReset() noexcept;

    /**
     * @brief Read the formatting context at the start of an independently shaped block.
     * @param offset UTF-16 start in the committed editor text.
     * @return Borrowed context valid through the current layout operation.
     */
    [[nodiscard]] virtual std::u16string_view GetParagraphContext(std::size_t offset) const;

    /**
     * @brief Discard retained paragraph shapes after a derived editor changes presentation rules.
     */
    void InvalidateTextPresentation() noexcept;

    /**
     * @brief Invalidate styled geometry beginning at a committed offset.
     * @param first First unit whose formatting changed.
     */
    void InvalidateTextPresentation(std::size_t first) noexcept;

    /**
     * @brief Supply a cache key for the current displayed block.
     * @param source Start in the underlying paragraph index.
     * @param first Start in the display text.
     * @param last Exclusive end in the display text.
     * @return Formatter context borrowed until the next shape query.
     */
    [[nodiscard]] virtual std::u16string_view
    GetEditorShapeContext(std::size_t source, std::size_t first, std::size_t last) const;

    /**
     * @brief Force independent blocks for paragraph-level formatting.
     * @return True when the specialized text editor supplies per-line styles.
     */
    [[nodiscard]] virtual bool UsesHardLineLayout() const noexcept;

    /**
     * @brief Allow an oversized source line to wrap across bounded, independent shaping blocks.
     * @return True for source controls that can add visual wrap boundaries without editing text.
     */
    [[nodiscard]] virtual bool ChunksLongLines() const noexcept;

    /**
     * @brief Customize a hard line before it is shaped.
     * @param style Mutable Skia paragraph parameters.
     * @param source Committed UTF-16 start of the block.
     * @return Leading indentation in logical pixels.
     */
    [[nodiscard]] virtual float ConfigureEditorParagraph(
        skia::textlayout::ParagraphStyle& style,
        std::size_t                       source) const;

    /**
     * @brief Borrow committed text without cloning the editor's document.
     * @return View valid until the next committed edit.
     */
    [[nodiscard]] std::u16string_view GetCommittedTextView() const noexcept;

    /**
     * @brief Take ownership of a validated native document without an encoding round trip.
     * @param value New UTF-16 text.
     * @return True when the text was valid for the current mode and was installed.
     */
    [[nodiscard]] bool SetCommittedText(std::u16string value);

    /**
     * @brief Commit one native history entry with an optional replacement presentation.
     * @param first Inclusive UTF-16 position in the committed document.
     * @param count Number of original units to replace.
     * @param text Replacement UTF-16 text.
     * @param install Callback applying synchronized presentation before layout.
     * @param selectionAfter Optional directional selection after the transaction.
     * @return True when the edit was valid and applied.
     */
    [[nodiscard]] bool ApplyDocumentEdit(
        std::size_t                                        first,
        std::size_t                                        count,
        std::u16string_view                                text,
        const std::function<void()>&                       install,
        std::optional<std::pair<std::size_t, std::size_t>> selectionAfter = {});

    /**
     * @brief Notify a derived editor of a committed replacement after the text changes.
     * @details Called before selection and layout notifications. Implementations can update
     * derived indexes while the new document is available.
     * @param offset Start of the replacement in UTF-16 code units.
     * @param erased Number of code units removed from the previous text.
     * @param inserted Number of code units inserted into the current text.
     * @param revision Revision of the current committed text.
     */
    virtual void OnCommittedTextSpliced(
        std::size_t   offset,
        std::size_t   erased,
        std::size_t   inserted,
        std::uint64_t revision) noexcept;

    /**
     * @brief Notify concrete editors when their committed selection has been updated.
     */
    virtual void OnEditorSelectionChanged();

    /**
     * @brief Publish the changed UTF-16 interval after text and presentation are committed.
     * @param first Start of the change.
     * @param erased Removed UTF-16 units.
     * @param inserted Inserted UTF-16 units.
     */
    virtual void OnEditorTextChanged(std::size_t first, std::size_t erased, std::size_t inserted);

    /**
     * @brief Merge the editor's default or focused outline with its configured border.
     * @return One state-dependent outline around the field.
     */
    [[nodiscard]] Detail::PaintBorderStyle GetPaintBorder() const noexcept override;

private:

    /**
     * @brief Holds the current committed document and directional selection.
     */
    using EditState = Detail::TextEditState;

    /**
     * @brief Pending committed splice awaiting notification after layout and selection update.
     */
    std::optional<std::array<std::size_t, 3>> pending_splice_;

    /**
     * @brief Inverse of a committed change, applied in UTF-16 code units.
     */
    struct EditDelta {
        /**
         * @brief Text to restore at the change offset.
         */
        std::u16string text_;

        /**
         * @brief Optional restoration of styled ranges or embedded objects.
         */
        std::function<void()> restore_presentation_;

        /**
         * @brief Start of the changed span in the document.
         */
        std::size_t offset_ = 0;

        /**
         * @brief Number of code units to erase before restoring the text.
         */
        std::size_t erase_count_ = 0;

        /**
         * @brief Selection anchor to restore after applying the change.
         */
        std::size_t anchor_ = 0;

        /**
         * @brief Moving selection endpoint to restore after applying the change.
         */
        std::size_t caret_ = 0;

        /**
         * @brief True when undoing this edit leaves the committed characters unchanged.
         */
        bool presentation_only_ = false;
    };

    /**
     * @brief Check limits, line breaks and input-mode constraints.
     * @param text Proposed full committed text.
     * @return True when the whole value can be represented in the current mode.
     */
    [[nodiscard]] bool IsValid(std::u16string_view text) const noexcept;

    /**
     * @brief Get the committed text's grapheme boundaries for editing and password masking.
     * @return UTF-16 offsets including both ends, valid until the committed text changes.
     */
    [[nodiscard]] const std::vector<std::uint32_t>& GetGraphemeBreaks() const;

    /**
     * @brief Resolve a requested UTF-16 position to a valid committed grapheme boundary.
     * @param offset Requested code-unit offset.
     * @param forward True to prefer the following boundary for an insertion caret.
     * @return Valid code-unit offset in the current document.
     */
    [[nodiscard]] std::size_t AlignOffset(std::size_t offset, bool forward = false) const;

    /**
     * @brief Replace a committed text range and emit the resulting value change.
     * @param first Replacement start in UTF-16 code units.
     * @param last Replacement end in UTF-16 code units.
     * @param text Insertion string.
     * @param selectionAfter Optional selection in the resulting document.
     * @param exact True for an input method's explicit scalar-aligned range.
     * @return True when the edit was accepted.
     */
    bool Replace(
        std::size_t                                        first,
        std::size_t                                        last,
        std::u16string_view                                text,
        std::optional<std::pair<std::size_t, std::size_t>> selectionAfter = {},
        bool                                               exact          = false);

    /**
     * @brief Apply a validated change and optionally save its inverse before modifying the text.
     * @param offset Start of the changed span in UTF-16 code units.
     * @param eraseCount Number of code units to remove.
     * @param text Replacement code units. Only the resulting document must be scalar-aligned.
     * @param history Destination for the inverse edit, or null for a private field.
     * @param restorePresentation Restore presentation.
     * @return True when the current block layout was updated to the new committed document.
     */
    [[nodiscard]] bool ReplaceCommittedSpan(
        std::size_t                  offset,
        std::size_t                  eraseCount,
        std::u16string_view          text,
        std::deque<EditDelta>*       history,
        const std::function<void()>& restorePresentation = {});

    /**
     * @brief Clear the preedit and publish the new display length or invalidate the old layout.
     * @param retained True when the existing index already reflects the committed value.
     */
    void RefreshCommittedLayout(bool retained) noexcept;

    /**
     * @brief Clear the candidate string and its selection.
     * @return True if there was a candidate.
     */
    bool ClearMarkedText() noexcept;

    /**
     * @brief Navigate or manipulate the current committed value.
     * @param command Portable edit command.
     * @param extend True to preserve the anchor while moving.
     * @return True if the command belongs to the editor.
     */
    bool Execute(TextCommand command, bool extend);

    /**
     * @brief Invalidate the paragraph and request an update.
     */
    void InvalidateText() noexcept;

    /**
     * @brief Publish new selection geometry while retaining the current paragraph.
     */
    void InvalidateSelection() noexcept;

    /**
     * @brief Restart the visible interval after an input or focus change.
     */
    void ResetCaretBlink() noexcept;

    /**
     * @brief Clear a preedit string without changing committed content.
     */
    void CancelTextComposition() noexcept override;

    /**
     * @brief Report a committed value change to direct callbacks and DOM listeners.
     */
    void NotifyChanged();

    /**
     * @brief Build or reuse shaped text for a particular viewport width.
     * @param width Available logical text width.
     */
    void LayoutText(float width) const;

    /**
     * @brief Read the current height of shaped and estimated document blocks.
     * @return Logical text extent.
     */
    [[nodiscard]] float GetTextHeight() const noexcept;

    /**
     * @brief Resolve the paragraph, candidate rectangle and any pending scroll without painting.
     * @param bounds Current editor-local bounds supplied by layout.
     * @param exactCaret True when a native query requests geometry even outside the viewport.
     * @return Geometry shared by native input queries and the next Skia paint.
     */
    [[nodiscard]] Detail::TextFieldGeometry ResolveTextGeometry(
        const SkRect& bounds,
        bool          exactCaret) const;

    /**
     * @brief Convert a committed UTF-16 offset to a display offset in the shaped paragraph.
     * @param offset Committed UTF-16 position.
     * @return Display offset, collapsed to one bullet per grapheme in password mode.
     */
    [[nodiscard]] std::size_t GetDisplayOffset(std::size_t offset) const noexcept;

    /**
     * @brief Identify the single-line mode that visually centers both text and caret.
     * @return True for explicit or default single-line centering.
     */
    [[nodiscard]] bool IsCenteredSingleLine() const noexcept;

    /**
     * @brief Leave room for the design cap band in centered single-line fields.
     * @return Vertical inset of the text clip in logical pixels.
     */
    [[nodiscard]] float GetTextInsetY() const noexcept;

    /**
     * @brief Compute text clipping and wrap width from element-local bounds.
     * @param bounds Element-local content bounds.
     * @return Available text area after reserved space and padding.
     */
    [[nodiscard]] SkRect GetTextViewport(const SkRect& bounds) const noexcept;

    /**
     * @brief Compute the optional vertical scrollbar track beside the text viewport.
     * @param viewport Text clip in element-local coordinates.
     * @return Track rectangle or empty when the scrollbar is disabled.
     */
    [[nodiscard]] SkRect GetScrollbarTrack(const SkRect& viewport) const noexcept;

    /**
     * @brief Return the vertical scroll range for the current text layout.
     * @param viewport Current editor text clip.
     * @return Maximum scroll position in logical pixels.
     */
    [[nodiscard]] double GetVerticalScrollLimit(const SkRect& viewport) const noexcept;

    /**
     * @brief Read the local text viewport for the last resolved layout.
     * @return Current text clip in element-local coordinates.
     */
    [[nodiscard]] SkRect GetLocalTextViewport() const noexcept;

    /**
     * @brief Translate a public committed range endpoint through a temporary preedit.
     * @param offset Committed UTF-16 position.
     * @param trailing True for the exclusive end of a selection or query.
     * @return UTF-16 position in the displayed text.
     */
    [[nodiscard]] std::size_t GetAccessibilityDisplayOffset(std::size_t offset, bool trailing)
        const noexcept;

    /**
     * @brief Scroll without moving the insertion point or selection.
     * @param offset Requested vertical position in logical pixels.
     * @param viewport Current editor text clip.
     * @return True if the scroll position changed.
     */
    bool ScrollVertically(double offset, const SkRect& viewport) noexcept;

    /**
     * @brief Handle captured scrollbar dragging and track clicks.
     * @param event Editor-local pointer input.
     * @param viewport Current editor text clip.
     * @return True while the pointer belongs to the scrollbar.
     */
    bool HandleScrollbarPointer(const PointerEvent& event, const SkRect& viewport);

    /**
     * @brief Return the top of the shaped paragraph in editor-local coordinates.
     * @param scrollY Vertical scroll distance in logical pixels.
     * @return Vertical origin including the viewport inset, alignment and scrolling.
     */
    [[nodiscard]] float GetTextOriginY(float scrollY) const noexcept;

    /**
     * @brief Compute the caret position within the shaped paragraph.
     * @param index Offset into display text in UTF-16 code units.
     * @return Rectangle in paragraph-local coordinates.
     */
    [[nodiscard]] SkRect GetCaret(std::size_t index) const;

    /**
     * @brief Map a paragraph coordinate to a valid committed grapheme boundary.
     * @param x Horizontal view-local coordinate.
     * @param y Vertical view-local coordinate.
     * @return Committed UTF-16 offset.
     */
    [[nodiscard]] std::size_t HitIndex(float x, float y) const;

    /**
     * @brief Revision of input state for discarding obsolete asynchronous paste results.
     */
    std::uint64_t revision_ = 0;

    /**
     * @brief Generation incremented only when committed text changes.
     */
    std::uint64_t document_revision_ = 0;

    /**
     * @brief Current byte-addressed context, reused while scrolling or resizing.
     */
    mutable std::optional<Detail::Utf8SurroundingText> surrounding_context_;

    /**
     * @brief Current committed value and selection state.
     */
    EditState edit_;

    /**
     * @brief Bounded undo history for committed edits.
     */
    std::deque<EditDelta> undo_;

    /**
     * @brief Bounded redo history after undo.
     */
    std::deque<EditDelta> redo_;

    /**
     * @brief Native preedit text to render over the active committed range.
     */
    std::u16string marked_;

    /**
     * @brief UTF-16 range in committed content temporarily replaced by the preedit.
     */
    std::pair<std::size_t, std::size_t> marked_range_{};

    /**
     * @brief Start of the selection within the preedit.
     */
    std::size_t marked_anchor_ = 0;

    /**
     * @brief Moving endpoint of the selection within the preedit.
     */
    std::size_t marked_caret_ = 0;

    /**
     * @brief True when the input method hides the insertion caret during preedit.
     */
    bool marked_caret_hidden_ = false;

    /**
     * @brief Placeholder shown before the first committed or marked character.
     */
    std::u16string placeholder_;

    /**
     * @brief Composite-specific presentation while the input has no editable focus.
     */
    std::u16string inactive_caption_;

    /**
     * @brief Current text input validation and privacy mode.
     */
    InputType input_type_ = InputType::TEXT;

    /**
     * @brief Maximum committed size in UTF-16 code units.
     */
    std::size_t max_length_ = 65536;

    /**
     * @brief True when the application supplied a text limit explicitly.
     */
    bool has_explicit_limit_ = false;

    /**
     * @brief True when wrapping and explicit newlines are allowed.
     */
    bool multiline_ = false;

    /**
     * @brief True while the editor has keyboard focus.
     */
    bool focused_ = false;

    /**
     * @brief True when the preceding frame could route native input to the editor.
     */
    bool caret_active_ = false;

    /**
     * @brief True when the caret is visible in the current frame.
     */
    bool caret_visible_ = false;

    /**
     * @brief Logical width of the insertion bar before scaling to physical pixels.
     */
    float caret_width_ = 2.f;

    /**
     * @brief True to draw a terminal-style block in place of the insertion bar.
     */
    bool block_caret_ = false;

    /**
     * @brief Monotonic start of the current caret blink cycle.
     */
    Window::Clock::time_point caret_epoch_{};

    /**
     * @brief True when the next paint needs to scroll the caret into the viewport.
     */
    bool reveal_caret_ = true;

    /**
     * @brief True during pointer selection drag.
     */
    bool dragging_ = false;

    /**
     * @brief True to reserve a vertical scrollbar in a multiline field.
     */
    bool vertical_scrollbar_ = false;

    /**
     * @brief Thumb fraction held by a captured pointer, if a scrollbar drag is active.
     */
    std::optional<float> scrollbar_grab_;

    /**
     * @brief Shaped paragraph reused until its text, style or viewport width changes.
     */
    mutable Detail::TextParagraph paragraph_;

    /**
     * @brief Reusable shaped blocks for large multiline text.
     */
    mutable std::unique_ptr<Detail::TextBlockLayout> block_layout_;

    /**
     * @brief Word boundary cache allocated when the first word shortcut is used.
     */
    std::unique_ptr<Detail::TextWordNavigation> word_navigation_;

    /**
     * @brief True while the current display text is served by the block layout.
     */
    mutable bool use_block_layout_ = false;

    /**
     * @brief Last available logical width used to shape the paragraph.
     */
    mutable float text_width_ = -1;

    /**
     * @brief Writing direction used to shape the currently cached paragraph.
     */
    mutable YGDirection paragraph_direction_ = YGDirectionInherit;

    /**
     * @brief Alignment inset for a non-scrolling right-to-left single line.
     */
    mutable float alignment_x_ = 0;

    /**
     * @brief Display text length used for caret and selection geometry.
     */
    mutable std::size_t display_length_ = 0;

    /**
     * @brief Cached committed grapheme offsets, empty until built for the current text.
     */
    mutable std::vector<std::uint32_t> grapheme_breaks_;

    /**
     * @brief Last painted caret rectangle used for blink damage in view-local logical pixels.
     */
    SkRect caret_rect_ = SkRect::MakeEmpty();

    /**
     * @brief Damped wheel movement carried across native display frames.
     */
    Detail::ScrollMotion scroll_motion_;

    /**
     * @brief Current paragraph scroll offset in logical pixels.
     */
    SkPoint scroll_ = SkPoint::Make(0, 0);

    /**
     * @brief Logical text font size.
     */
    float font_size_ = 13;

    /**
     * @brief Cap height of the configured primary typeface, reused across text edits.
     */
    mutable std::optional<float> cap_height_;

    /**
     * @brief Explicit vertical alignment, or the default for the current single or multiline mode.
     */
    std::optional<float> vertical_alignment_;

    /**
     * @brief Fill color of the scrollbar track when the document overflows.
     */
    SkColor scrollbar_track_color_ = 0xffe7ebf1;

    /**
     * @brief Fill color of the draggable scrollbar thumb.
     */
    SkColor scrollbar_thumb_color_ = 0xff80899e;

    /**
     * @brief Themeable text color and default bar caret color.
     */
    SkColor text_color_ = SkColorSetRGB(28, 31, 38);

    /**
     * @brief Explicit placeholder color, or the default translucent text color.
     */
    std::optional<SkColor> placeholder_color_;

    /**
     * @brief Explicit caret color, with a style-dependent default when absent.
     */
    std::optional<SkColor> caret_color_;

    /**
     * @brief Explicit selection fill, or the translucent accent when absent.
     */
    std::optional<SkColor> selection_color_;

    /**
     * @brief Themeable focused border, selection and composition accent.
     */
    SkColor accent_ = SkColorSetRGB(43, 101, 214);

    /**
     * @brief Border of the editor while it does not have keyboard focus.
     */
    SkColor outline_color_ = SkColorSetRGB(179, 186, 199);

    /**
     * @brief Logical thickness of the editor's focus-aware outline.
     */
    float outline_width_ = 1;

    /**
     * @brief Optional preferred family, weight and slant for editor text and preedit.
     */
    std::unique_ptr<Detail::TextAppearance> appearance_;

    /**
     * @brief Single line face used by the text field.
     */
    sk_sp<SkTypeface> single_line_face_;

    /**
     * @brief Whether center line is active for the text field.
     */
    bool center_line_ = false;

    /**
     * @brief Shared value callback safe against replacement during delivery.
     */
    std::shared_ptr<std::function<void(TextField&)>> changed_;
};
}

#endif
