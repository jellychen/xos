/**
 * @file markdown-editor.h
 * @brief Declares the incremental native Markdown source editor.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_EDITOR_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_EDITOR_H

#include "sublime-editor.h"

#include "common/thread/task-ticket.h"

#include <filesystem>

namespace XOS::UI {

class MarkdownView;

namespace Detail {
struct MarkdownPreviewJob;
}

/**
 * @brief Edits Markdown source with the virtualized desktop text editor.
 * @details Subscribe to markdown-edited for a lightweight change signal. Refresh a preview
 *          explicitly when the application wants to parse a new source snapshot.
 */
class MarkdownEditor final : public SublimeEditor {
public:

    /**
     * @brief Configure a multiline Markdown editor with neutral colors.
     */
    MarkdownEditor();

    /**
     * @brief Cancel any preview work still owned by this editor.
     */
    ~MarkdownEditor() override;

    /**
     * @brief Apply source, syntax colors, or a standard source editor property.
     * @param name Property name.
     * @param value UTF-8 property value.
     * @return True when recognized and valid.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Replace committed Markdown source and reset undo history.
     * @param markdown UTF-8 source.
     * @return True when accepted.
     */
    [[nodiscard]] bool SetMarkdown(std::string_view markdown);

    /**
     * @brief Read the committed Markdown source, excluding native IME preedit.
     * @return Owned UTF-8 snapshot.
     */
    [[nodiscard]] std::string GetMarkdown() const;

    /**
     * @brief Replace the editor's contents with a UTF-8 Markdown file.
     * @param path File selected by the application.
     * @return True when read and installed.
     */
    [[nodiscard]] bool LoadFile(const std::filesystem::path& path);

    /**
     * @brief Publish a source snapshot to a separately themed native preview.
     * @param preview Markdown view receiving the source.
     * @return True when accepted by the preview.
     */
    [[nodiscard]] bool RefreshPreview(MarkdownView& preview) const;

    /**
     * @brief Bind a live preview that updates automatically after committed edits.
     * @param preview View owned by the application or its layout. Null disables the binding.
     * @details Use from the UI thread. Parsing is coalesced while an Application is attached.
     */
    void SetLivePreview(std::shared_ptr<MarkdownView> preview);

    /**
     * @brief Wrap the selection in a single undoable Markdown format operation.
     * @param prefix UTF-8 literal placed before the selection.
     * @param suffix UTF-8 literal placed after the selection.
     * @return True when the operation was applied.
     */
    [[nodiscard]] bool WrapSelection(std::string_view prefix, std::string_view suffix);

protected:

    /**
     * @brief Schedule an initial preview after the editor enters a hosted layout.
     */
    void OnLayout() override;

    /**
     * @brief Queue the replaced document for live preview without parsing on the input path.
     */
    void OnCommittedTextReset() noexcept override;

    /**
     * @brief Limit shaping work after edits to very long Markdown source lines.
     * @return True to allow extra visual wraps while keeping logical lines intact.
     */
    [[nodiscard]] bool ChunksLongLines() const noexcept override;

    /**
     * @brief Paint syntax on only the blocks the editor currently shapes.
     * @param builder Borrowed Skia paragraph builder.
     * @param text Visible source block.
     * @param style Inherited font, ink and metrics.
     * @param context Unused base lexical state.
     */
    void AppendParagraphText(
        skia::textlayout::ParagraphBuilder& builder,
        const std::u16string&               text,
        const skia::textlayout::TextStyle&  style,
        std::u16string_view                 context) const override;

    /**
     * @brief Publish the lightweight committed Markdown change signal.
     * @param first First changed UTF-16 position.
     * @param erased Number of removed UTF-16 units.
     * @param inserted Number of inserted UTF-16 units.
     */
    void OnEditorTextChanged(std::size_t first, std::size_t erased, std::size_t inserted) override;

private:

    /**
     * @brief Retained for manual and asynchronous previews of a mounted document.
     */
    std::filesystem::path asset_directory_;

    /**
     * @brief Record a new source generation and coalesce nearby edits.
     */
    void QueuePreview() noexcept;

    /**
     * @brief Abandon the current snapshot and cancel any unclaimed worker task.
     */
    void DiscardPreview() noexcept;

    /**
     * @brief Schedule one UI-thread preview step while this editor is hosted.
     */
    void SchedulePreview();

    /**
     * @brief Capture or retry the latest preview once its debounce deadline has elapsed.
     */
    void AdvancePreview();

    /**
     * @brief Submit an initial preview or rewrap a completed result on the worker.
     * @param preview Target that provides the current wrap width.
     * @return True when the worker accepted the job.
     */
    bool SubmitPreview(MarkdownView& preview);

    /**
     * @brief Publish a worker reply or rewrap it for a changed viewport.
     * @param job Completed result transferred back to this UI sequence.
     */
    void FinishPreview(const std::shared_ptr<Detail::MarkdownPreviewJob>& job);

    /**
     * @brief Ink for heading, list and emphasis syntax.
     */
    SkColor syntax_color_ = 0xff265e83;

    /**
     * @brief Ink for inline code.
     */
    SkColor code_color_ = 0xff72501f;

    /**
     * @brief Destination retained only by the application or surrounding layout.
     */
    std::weak_ptr<MarkdownView> live_preview_;

    /**
     * @brief Latest snapshot, retained during backpressure and while awaiting a reply.
     */
    std::shared_ptr<Detail::MarkdownPreviewJob> preview_job_;

    /**
     * @brief Worker ticket for the snapshot awaiting a reply, or empty before submission.
     */
    Common::TaskTicket preview_ticket_;

    /**
     * @brief Monotonic timestamp when the latest source becomes eligible for preview.
     */
    Window::Clock::time_point preview_due_;

    /**
     * @brief Generation invalidated by later source edits or preview binding changes.
     */
    std::uint64_t preview_generation_ = 0;

    /**
     * @brief Generation successfully published or rejected by the preview parser.
     */
    std::uint64_t preview_finished_ = 0;

    /**
     * @brief Host owning the scheduled one-shot callback, if any.
     */
    std::weak_ptr<ElementHost> preview_host_;

    /**
     * @brief Whether a one-shot step is pending on the current application loop.
     */
    bool preview_queued_ = false;
};

}

#endif
