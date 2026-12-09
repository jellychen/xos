/**
 * @file markdown-editor.cc
 * @brief Applies visible-block syntax styling and undoable Markdown edits.
 */

#include "markdown-editor.h"

#include "markdown-view.h"
#include "markdown-parser.h"
#include "markdown-preview-job.h"
#include "attr/attributes.h"
#include "platform/application.h"
#include "platform/unicode.h"
#include "common/thread/task-thread.h"

#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skparagraph/include/TextStyle.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace XOS::UI {
namespace {

using skia::textlayout::ParagraphBuilder;
using skia::textlayout::TextStyle;
using namespace std::chrono_literals;

/**
 * @brief Share one bounded parse worker across live editors.
 * @return Borrowed thread, or null when worker creation failed.
 */
Common::TaskThread* GetMarkdownWorker() {
    static const auto worker = Common::TaskThread::Start(64);
    return worker ? worker.GetValue().get() : nullptr;
}

/**
 * @brief Shape text against the captured viewport without sharing mutable paragraph caches.
 * @param job Job receiving its completed layout before publication.
 */
void PrepareMarkdownPreview(Detail::MarkdownPreviewJob& job) {
    const auto stop = job.stop_.get_token();
    if (!job.runs_) {
        job.runs_ = Detail::ParseMarkdown(job.source_, job.style_, {}, stop);
    }
    if (stop.stop_requested() || !job.runs_ || !job.request_ ||
        job.request_->width_ <= 0 || job.runs_->empty()) {
        return;
    }
    if (!job.layout_) {
        std::u16string           text;
        std::vector<std::size_t> runEnds;
        text.reserve(job.source_.size());
        runEnds.reserve(job.runs_->size());
        for (const auto& run : *job.runs_) {
            if (stop.stop_requested()) {
                return;
            }
            text.append(Detail::ToUtf16(run.text_));
            runEnds.push_back(text.size());
        }
        auto layout = std::make_unique<Detail::RichTextLayout>();
        layout->Build(text, *job.runs_, runEnds, job.request_->style_, true, stop);
        if (stop.stop_requested() || layout->NeedsBuild()) {
            return;
        }
        job.layout_ = std::move(layout);
    }
    // Width can change while text is being shaped. Wrap once at the most recent viewport.
    job.request_->width_ = job.wrap_width_.load(std::memory_order_relaxed);
    static_cast<void>(job.layout_->Layout(job.request_->width_, stop));
}

/**
 * @brief Add one styled source range without altering its UTF-16 length.
 * @param builder Destination paragraph builder.
 * @param text Source range.
 * @param style Style to install on this range.
 */
void AddStyledText(ParagraphBuilder& builder, std::u16string_view text, const TextStyle& style) {
    if (!text.empty()) {
        builder.pushStyle(style);
        builder.addText(std::u16string(text));
        builder.pop();
    }
}

/**
 * @brief Highlight syntax in one displayed source line, visiting each token once.
 * @param builder Destination paragraph builder.
 * @param line Source line without its newline.
 * @param plain Inherited font and color.
 * @param syntax Color for Markdown formatting delimiters.
 * @param code Color for code delimiters and their content.
 */
void AddLine(
    ParagraphBuilder&   builder,
    std::u16string_view line,
    const TextStyle&    plain,
    const TextStyle&    syntax,
    const TextStyle&    code) {
    const auto start = line.find_first_not_of(u" \t");
    if (start == std::u16string_view::npos) {
        AddStyledText(builder, line, plain);
        return;
    }
    if (line.substr(start).starts_with(u"~~~") || line.substr(start).starts_with(u"```")) {
        AddStyledText(builder, line, code);
        return;
    }
    const auto headingEnd = line.find_first_not_of(u'#', start);
    if (line[start] == u'#' && headingEnd != std::u16string_view::npos && headingEnd - start <= 6 &&
        (line[headingEnd] == u' ' || line[headingEnd] == u'\t')) {
        AddStyledText(builder, line, syntax);
        return;
    }
    std::size_t literal = 0;
    for (std::size_t index = start; index < line.size();) {
        const auto ch = line[index];
        if (ch == u'\\') {
            index = std::min(line.size(), index + 2);
            continue;
        }
        if (ch == u'`') {
            AddStyledText(builder, line.substr(literal, index - literal), plain);
            const auto close = line.find(u'`', index + 1);
            const auto end   = close == std::u16string_view::npos ? line.size() : close + 1;
            AddStyledText(builder, line.substr(index, end - index), code);
            literal = index = end;
            continue;
        }
        if (ch == u'*' || ch == u'_' || ch == u'~' || ch == u'[' || ch == u']' ||
            (index == start && (ch == u'>' || ch == u'-' || ch == u'+'))) {
            AddStyledText(builder, line.substr(literal, index - literal), plain);
            auto end = index + 1;
            while (end < line.size() && line[end] == ch) {
                ++end;
            }
            AddStyledText(builder, line.substr(index, end - index), syntax);
            literal = index = end;
        } else {
            ++index;
        }
    }
    AddStyledText(builder, line.substr(literal), plain);
}

}

/**
 * @brief Start from the source editor's large-document settings and install a neutral palette.
 */
MarkdownEditor::MarkdownEditor() {
    SetBackground(0xfffcfcfc);
    TextField::SetAttribute("text-color", "#25282B");
    TextField::SetAttribute("outline-color", "#C0C6CB");
    TextField::SetAttribute("accent-color", "#306A96");
    TextField::SetAttribute("scrollbar-thumb-color", "#8F989E");
    TextField::SetAttribute("scrollbar-track-color", "transparent");
    SublimeEditor::SetAttribute("gutter-background", "#F4F5F6");
    SublimeEditor::SetAttribute("gutter-color", "#676F76");
}

/**
 * @brief Release this editor's claim on any running preview.
 */
MarkdownEditor::~MarkdownEditor() {
    if (preview_job_) {
        preview_job_->stop_.request_stop();
    }
}

/**
 * @brief Accept Markdown source or theme roles alongside existing editor attributes.
 * @param name Declarative property.
 * @param value Attribute value.
 * @return True when the value was applied.
 */
bool MarkdownEditor::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "markdown" || name == "text") {
        return SetMarkdown(value);
    }
    if (name == "src") {
        return LoadFile(std::filesystem::path(
            std::u8string_view(reinterpret_cast<const char8_t*>(value.data()), value.size())));
    }
    if (name == "markdown-syntax-color" || name == "markdown-code-color") {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        auto& target = name == "markdown-syntax-color" ? syntax_color_ : code_color_;
        if (target != *color) {
            target = *color;
            InvalidateTextPresentation();
        }
        return true;
    }
    if (name == "language") {
        return value == "markdown";
    }
    return SublimeEditor::SetAttribute(name, value);
}

/**
 * @brief Replace the current source.
 * @param markdown Borrowed UTF-8 text.
 * @return True when installed.
 */
bool MarkdownEditor::SetMarkdown(std::string_view markdown) {
    if (!SetText(markdown)) {
        return false;
    }
    SchedulePreview();
    return true;
}

/**
 * @brief Read an owned snapshot of the Markdown source.
 * @return UTF-8 source.
 */
std::string MarkdownEditor::GetMarkdown() const {
    return GetText();
}

/**
 * @brief Read a local Markdown file into the editor.
 * @param path Local source file.
 * @return True when read and installed.
 */
bool MarkdownEditor::LoadFile(const std::filesystem::path& path) {
    const auto text = Detail::ReadMarkdownFile(path);
    return text && SetMarkdown(*text);
}

/**
 * @brief Refresh a Markdown viewer at an application-selected time.
 * @param preview Target native view.
 * @return True when the document was published.
 */
bool MarkdownEditor::RefreshPreview(MarkdownView& preview) const {
    return preview.SetMarkdown(GetMarkdown());
}

/**
 * @brief Attach or detach a live destination without claiming ownership of the view.
 * @param preview Application-owned view, or null to stop updates.
 */
void MarkdownEditor::SetLivePreview(std::shared_ptr<MarkdownView> preview) {
    if (live_preview_.lock() != preview) {
        live_preview_ = std::move(preview);
        QueuePreview();
        SchedulePreview();
    }
}

/**
 * @brief Prepare the latest source and the newly selected rendering roles together.
 */
void MarkdownEditor::RefreshLivePreview() {
    QueuePreview();
    SchedulePreview();
}

/**
 * @brief Coalesce committed changes for a short idle period before taking a snapshot.
 */
void MarkdownEditor::QueuePreview() noexcept {
    ++preview_generation_;
    if (preview_job_) {
        preview_job_->stop_.request_stop();
    }
    preview_due_ = Window::Clock::now() + 75ms;
}

/**
 * @brief Transfer a snapshot or ready-to-reflow result to the worker.
 * @param job Work still owned exclusively on this thread.
 * @return True once the worker owns the next step.
 */
bool MarkdownEditor::SubmitPreview(const std::shared_ptr<Detail::MarkdownPreviewJob>& job) {
    auto* worker = GetMarkdownWorker();
    if (!worker) {
        return false;
    }
    job->wrap_width_.store(job->request_ ? job->request_->width_ : 0.f, std::memory_order_relaxed);
    const bool wasReady = job->ready_.exchange(false, std::memory_order_relaxed);
    if (!worker->TryPost([job] {
            try {
                PrepareMarkdownPreview(*job);
            } catch (...) {
                // Keep the previous preview visible if this snapshot could not be prepared.
                job->runs_.reset();
            }
            if (!job->runs_ || job->stop_.stop_requested()) {
                job->runs_.reset();
                job->layout_.reset();
            }
            job->ready_.store(true, std::memory_order_release);
        })) {
        job->ready_.store(wasReady, std::memory_order_relaxed);
        return false;
    }
    preview_job_ = job;
    return true;
}

/**
 * @brief Poll only while a source generation needs to start or a worker result is pending.
 */
void MarkdownEditor::SchedulePreview() {
    if (preview_finished_ == preview_generation_ || live_preview_.expired()) {
        return;
    }
    const auto host = GetElementHost();
    if (preview_host_.lock() != host) {
        preview_host_   = host;
        preview_queued_ = false;
    }
    if (preview_queued_ || !host) {
        return;
    }
    if (auto* app = GetApplication()) {
        const auto delay = preview_job_ ? 16ms
                                        : std::max(
                                              1ms,
                                              std::chrono::ceil<std::chrono::milliseconds>(
                                                  preview_due_ - Window::Clock::now()));
        const auto weak  = weak_from_this();
        preview_queued_  = app->StartTimer(delay, false, [weak, owner = preview_host_] {
            if (const auto keepAlive = weak.lock()) {
                auto& editor = static_cast<MarkdownEditor&>(*keepAlive);
                if (const auto active = owner.lock();
                    !active || editor.GetElementHost() != active) {
                    return;
                }
                editor.preview_queued_ = false;
                editor.AdvancePreview();
            }
        }) != 0;
    }
}

/**
 * @brief Read the completed parse on the UI thread or submit the latest document after idle.
 */
void MarkdownEditor::AdvancePreview() {
    const auto preview = live_preview_.lock();
    if (!preview || !GetApplication()) {
        return;
    }
    if (preview_job_) {
        if (const auto width = preview->GetContentBounds().width(); width > 0) {
            preview_job_->wrap_width_.store(width, std::memory_order_relaxed);
        }
    }
    if (preview_job_ && preview_job_->ready_.load(std::memory_order_acquire)) {
        auto finished = std::exchange(preview_job_, {});
        if (finished->generation_ == preview_generation_ && finished->style_ == preview->style_) {
            if (finished->runs_ && !preview->images_) {
                auto current = preview->GetPreviewLayoutRequest();
                if (current.width_ > 0 && (!finished->request_ || current != *finished->request_)) {
                    // The source is already parsed. Keep shaping for a width-only change.
                    std::unique_ptr<Detail::RichTextLayout> oldLayout;
                    if (finished->layout_ && current.style_ != finished->request_->style_) {
                        oldLayout = std::move(finished->layout_);
                    }
                    const auto previous = std::exchange(finished->request_, std::move(current));
                    if (!SubmitPreview(finished)) {
                        finished->request_ = previous;
                        if (oldLayout) {
                            finished->layout_ = std::move(oldLayout);
                        }
                        preview_job_ = std::move(finished);
                    }
                    SchedulePreview();
                    return;
                }
            }
            preview_finished_ = finished->generation_;
            if (finished->runs_ &&
                !preview->IsPreviewCurrent(finished->source_, finished->style_)) {
                static_cast<void>(preview->Update(
                    std::move(finished->source_),
                    std::move(finished->style_),
                    preview->images_,
                    std::move(finished->runs_),
                    std::move(finished->layout_)));
            }
        }
    }
    if (!preview_job_ && preview_finished_ != preview_generation_ &&
        Window::Clock::now() >= preview_due_) {
        auto job         = std::make_shared<Detail::MarkdownPreviewJob>();
        job->generation_ = preview_generation_;
        job->source_     = GetMarkdown();
        job->style_      = preview->style_;
        if (!preview->images_) {
            const auto request = preview->GetPreviewLayoutRequest();
            if (request.width_ > 0) {
                job->request_ = request;
            }
        }
        if (preview->IsPreviewCurrent(job->source_, job->style_) || !GetMarkdownWorker()) {
            preview_finished_ = preview_generation_;
        } else if (!SubmitPreview(job)) {
            preview_due_ = Window::Clock::now() + 30ms;
        }
    }
    SchedulePreview();
}

/**
 * @brief Start a preview which was bound before native window attachment.
 */
void MarkdownEditor::OnLayout() {
    SublimeEditor::OnLayout();
    SchedulePreview();
}

/**
 * @brief Invalidate an in-flight preview when an application installs another document.
 */
void MarkdownEditor::OnCommittedTextReset() noexcept {
    QueuePreview();
}

/**
 * @brief Surround the selection while keeping the selected content editable.
 * @param prefix UTF-8 text to insert before the selection.
 * @param suffix UTF-8 text to insert after the selection.
 * @return True after applying one undoable edit.
 */
bool MarkdownEditor::WrapSelection(std::string_view prefix, std::string_view suffix) {
    if (!IsEnabled() || HasMarkedText()) {
        return false;
    }
    auto before = Detail::ToUtf16(prefix);
    auto after  = Detail::ToUtf16(suffix);
    if ((!prefix.empty() && before.empty()) || (!suffix.empty() && after.empty())) {
        return false;
    }
    const auto state         = QueryTextInputState(TextInputQuery::SUMMARY);
    const auto [first, last] = std::minmax(state.anchor_, state.caret_);
    const auto length        = before.size();
    before.append(GetCommittedTextView().substr(first, last - first));
    before.append(after);
    return ApplyDocumentEdit(
        first, last - first, before, {}, std::pair(state.anchor_ + length, state.caret_ + length));
}

/**
 * @brief Keep pathological source lines editable without reshaping the whole line.
 * @return True to split long source lines at grapheme boundaries.
 */
bool MarkdownEditor::ChunksLongLines() const noexcept {
    return true;
}

/**
 * @brief Shape the source as small visible blocks and preserve line breaks and caret offsets.
 * @param builder Borrowed Skia builder.
 * @param text Displayed source.
 * @param style Base text style.
 * @param context Unused lexical state.
 */
void MarkdownEditor::AppendParagraphText(
    ParagraphBuilder&     builder,
    const std::u16string& text,
    const TextStyle&      style,
    std::u16string_view   context) const {
    static_cast<void>(context);
    auto syntax = style;
    syntax.setColor(syntax_color_);
    auto code = style;
    code.setColor(code_color_);
    std::u16string_view pending(text);
    for (auto end = pending.find(u'\n'); end != std::u16string_view::npos;
         end      = pending.find(u'\n')) {
        AddLine(builder, pending.substr(0, end), style, syntax, code);
        AddStyledText(builder, pending.substr(end, 1), style);
        pending.remove_prefix(end + 1);
    }
    AddLine(builder, pending, style, syntax, code);
}

/**
 * @brief Emit an edit signal without serializing the entire source for subscribers.
 * @param first First changed UTF-16 position.
 * @param erased Number of removed UTF-16 units.
 * @param inserted Number of inserted UTF-16 units.
 */
void MarkdownEditor::OnEditorTextChanged(
    std::size_t first,
    std::size_t erased,
    std::size_t inserted) {
    if (!live_preview_.expired()) {
        QueuePreview();
        SchedulePreview();
    }
    if (HasEventSubscriber("markdown-edited")) {
        static_cast<void>(EmitEvent("markdown-edited"));
    }
    TextField::OnEditorTextChanged(first, erased, inserted);
}

}
