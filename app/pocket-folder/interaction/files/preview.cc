/**
 * @file preview.cc
 * @brief Keep bounded image and text previews off the directory rendering path.
 */

#include "preview.h"
#include "media-preview.h"
#include "actions.h"
#include "file-icon.h"
#include "../dialog/modal.h"
#include "../shared/motion.h"
#include "../../biz/storage/preview.h"
#include "../../biz/settings/files.h"
#include "../../platform/desktop.h"

#include <algorithm>
#include <components/ui/view/controller/ext/markdown-view.h>
#include <common/strings/utf8.h>
#include <common/thread/task-thread.h>
#include "../shared/preview-image.h"
#include <components/ui/view/controller/basic/image.h>
#include <include/core/SkImage.h>

namespace XOS::PocketFolder {

namespace {

/**
 * @brief A decoded result contains no borrowed workspace handles or UI objects.
 */
struct Content {
    /**
     * @brief Read result, optional raster and source pixel dimensions.
     */
    Status         status_ = Status::IO_ERROR;
    sk_sp<SkImage> image_;
    SkISize        size_ = {};

    /**
     * @brief Validated UTF-8 when displaying a small document.
     */
    std::string text_;
    bool        markdown_ = false;
};

/**
 * @brief Include extensionless notes and source files after UTF-8 validation.
 * @param icon File category assigned from the display name.
 * @return True for formats that can be inspected as plain text.
 */
bool TextCandidate(std::string_view icon) {
    return icon == "files/text.svg" || icon == "files/source.svg" || icon == "files/sheet.svg" ||
           icon == "files/file.svg" || icon == "files/unknown.svg";
}

/**
 * @brief Read under the directory lease and decode after releasing it.
 * @param reader Revocable workspace visitor.
 * @param path Absolute file name.
 * @param version Retained snapshot or zero.
 * @param edge Maximum physical output edge, zero for a text document.
 * @param prefix Read a bounded excerpt for the inspector.
 * @return A complete preview or a typed failure.
 */
Content ReadContent(
    const Directory::Reader& reader,
    const std::string&       path,
    std::int64_t             version,
    int                      edge,
    bool                     prefix) {
    Content content;
    auto    extension = path.substr(path.rfind('.') + 1);
    std::transform(extension.begin(), extension.end(), extension.begin(), [](char c) {
        return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    });
    content.markdown_ =
        extension == "md" || extension == "markdown" || extension == "mdown" || extension == "mkd";
    std::vector<unsigned char> bytes;
    const std::size_t          limit =
        edge ? (edge > 160 ? 32 : 4) * 1024 * 1024 : (content.markdown_ ? 256 : 16) * 1024;
    if (!reader([&](Workspace& workspace) {
            content.status_ = prefix ? PreviewPrefix(workspace, path, version, bytes)
                                     : PreviewBytes(workspace, path, version, limit, bytes);
        })) {
        content.status_ = Status::NOT_OPEN;
        return content;
    }
    if (content.status_ != Status::SUCCESS || bytes.empty()) {
        return content;
    }
    std::string_view raw(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (prefix && raw.size() == 2049) {
        std::size_t end = raw.size() - 1;
        while (end && (bytes[end] & 0xc0) == 0x80) {
            --end;
        }
        raw = raw.substr(0, end);
    }
    if (edge) {
        content.image_ = DecodeArtwork(raw, edge, &content.size_);
        if (!content.image_) {
            content.status_ = Status::INVALID_ARGUMENT;
        }
    } else if (Common::IsValidUtf8(raw) && raw.find('\0') == raw.npos) {
        content.text_ = raw.starts_with("\xef\xbb\xbf") ? raw.substr(3) : raw;
    } else {
        content.status_ = Status::INVALID_ARGUMENT;
    }
    return content;
}

/**
 * @brief Render Markdown without loading files or external images referenced by a document.
 * @param parent Fixed inspector viewport or modal scroll content.
 * @param source Valid UTF-8 excerpt or full read-only source.
 * @param modal True for the expanded preview.
 * @return False when the caller should display the original text.
 */
bool Markdown(Group& parent, std::string_view source, bool modal) {
    auto              document = std::make_shared<UI::MarkdownView>();
    UI::MarkdownStyle style;
    style.body_color_      = kInk;
    style.body_size_       = modal ? 14 : 12;
    style.link_color_      = kLink;
    style.code_color_      = 0xfff4cc93;
    style.code_background_ = 0xff2c2c2d;
    style.marker_color_    = 0xff90b1d8;
    style.rule_color_      = 0xff424244;
    style.paragraph_gap_   = modal ? 8 : 5;
    if (!document->SetMarkdownStyle(std::move(style)) || !document->SetMarkdown(source)) {
        return false;
    }
    document->SetSelectable(modal);
    Style(
        *document,
        {
            {         "id", modal ? "preview-markdown" : "file-markdown"},
            {      "width",                                       "100%"},
            {"flex-shrink",                                          "0"}
    });
    parent.AddChild(document);
    return true;
}

/**
 * @brief Publish only to the exact view which requested the bytes.
 * @param box Active preview destination.
 * @param content Decoded bytes returned by the worker.
 * @param caption Optional image metadata label.
 * @param modal True for the full-size document.
 * @param motion Whether to animate newly decoded artwork.
 */
void PaintContent(Group& box, Content& content, const Label& caption, bool modal, bool motion) {
    if (!content.image_ && !modal && (!caption || content.status_ != Status::SUCCESS)) {
        return;
    }
    while (!box.GetChildren().empty()) {
        (void)box.RemoveChild(*box.GetChildren().back());
    }
    if (content.image_) {
        auto image = std::make_shared<UI::ImageView>();
        image->SetSize("100%", "100%");
        image->SetCover(!modal && !caption);
        image->SetClipToOutline(true);
        image->SetCornerRadius(caption || modal ? 10 : 5);
        image->SetBackground(ArtworkBackdrop(*content.image_));
        image->SetImage(std::move(content.image_));
        image->SetAttribute("id", modal ? "preview-image" : caption ? "file-image" : "row-image");
        box.AddChild(image);
        if (caption) {
            caption->SetText(
                std::string(caption->GetText()) + " · " + std::to_string(content.size_.width()) +
                " × " + std::to_string(content.size_.height()));
        }
        if (motion && (caption || modal)) {
            Enter(*image, 0, 0, .88f);
        }
    } else if (!modal && !content.text_.empty()) {
        box.SetClipToOutline(true);
        box.SetCornerRadius(10);
        Style(
            box,
            {
                {    "align-items",    "stretch"},
                {"justify-content", "flex-start"},
                {        "padding",         "12"},
                {  "padding-right",         "34"}
        });
        if (content.markdown_ && Markdown(box, content.text_, false)) {
            return;
        }
        auto paragraph = Paragraph(box, content.text_);
        paragraph->SetTextColor(kInk);
        paragraph->SetFontSize(12);
        paragraph->SetAttribute("id", "file-text");
        paragraph->SetAttribute("height", "109");
    } else if (!content.text_.empty()) {
        auto document = Scroll(box);
        if (content.markdown_ && Markdown(*document, content.text_, true)) {
            return;
        }
        auto paragraph = Paragraph(*document, content.text_);
        paragraph->SetAttribute("id", "preview-text");
        paragraph->SetTextColor(kInk);
    } else {
        auto message = Line(
            box,
            Text(
                content.status_ == Status::TOO_LARGE ? "previewLarge"
                : content.status_ == Status::SUCCESS ? "previewEmpty"
                                                     : "previewNA"),
            13,
            kQuiet);
        message->SetAttribute("id", "preview-fallback");
    }
}

/**
 * @brief Present a decoded preview at its natural aspect ratio within the parent.
 * @param desktop Current file browser.
 * @param path Absolute path for the export action.
 * @param version Saved version or zero.
 * @param size Logical length in bytes.
 * @param content Worker result consumed by the modal.
 */
void ShowFile(
    Desktop&               desktop,
    const std::string&     path,
    std::int64_t           version,
    std::uint64_t          size,
    Content&               content,
    const Strata::Version* media = nullptr) {
    const auto name   = path.substr(path.rfind('/') + 1);
    const auto icon   = FileIcon(name);
    const bool photo  = icon == "files/photo.svg";
    const bool text   = TextCandidate(icon);
    auto       form   = Form(name);
    auto       box    = Box(*form);
    int        height = 155;
    const bool movie  = media && icon == "files/film.svg";
    if (movie) {
        height = std::clamp(
            static_cast<int>(desktop.window_->GetMetrics().GetLogicalHeight()) - 196, 150, 435);
    } else if (content.image_) {
        const int available =
            static_cast<int>(desktop.window_->GetMetrics().GetLogicalHeight()) - 196;
        height = std::clamp(
            (710 * content.image_->height() + content.image_->width() - 1) /
                content.image_->width(),
            120,
            std::max(available, 120));
    } else if (content.markdown_ && !content.text_.empty()) {
        const int available =
            static_cast<int>(desktop.window_->GetMetrics().GetLogicalHeight()) - 196;
        height = std::clamp(
            102 +
                static_cast<int>(std::count(content.text_.begin(), content.text_.end(), '\n')) * 28,
            120,
            std::max(120, std::min(490, available)));
    } else if (text) {
        const auto lines = std::count(content.text_.begin(), content.text_.end(), '\n') + 1 +
                           content.text_.size() / 42;
        height           = 42 + 20 * static_cast<int>(std::min<std::size_t>(lines, 12));
    }
    box->SetAttribute("margin-bottom", photo ? "-9" : "-10");
    Style(
        *box,
        {
            {         "height", std::to_string(height)},
            {  "corner-radius",                   "10"},
            {    "align-items",               "center"},
            {"justify-content",               "center"}
    });
    box->SetBackground(kPaper);
    if (media) {
        PreviewMedia(desktop, *box, path, version, *media, true);
    } else if (photo || text) {
        if (text) {
            box->SetAttribute("padding", "15");
            box->SetAttribute("align-items", "stretch");
        }
        PaintContent(*box, content, {}, true, desktop.Motion());
    } else {
        Art(*box, icon, 64);
        Line(*box, Text("previewNA"), 13, kQuiet)->SetAttribute("id", "preview-fallback");
    }
    auto note = Line(
        *form,
        FileKind(icon) + " · " + Size(size) + "   ·   " +
            (version ? Text("readOnly") + " v" + std::to_string(version) : Text("selected")),
        13,
        kQuiet);
    note->SetAttribute("id", "preview-source");
    auto exportFile = Present(
        desktop,
        form,
        name,
        Text("export"),
        [] { return std::string{}; },
        false,
        photo || movie      ? 760
        : content.markdown_ ? 640
                            : kFormWidth);
    exportFile->SetAttribute(
        "svg-icon-src", DisplayPath(Platform::Assets() / "icons/Download.svg"));

    /*
     * Keep the preview as the owner while the save picker is open. Cancelling
     * the picker returns to the same file without dismissing the preview.
     */
    exportFile->SetOnClick([&desktop, path, version] { ExportEntry(desktop, path, version); });
}

/**
 * @brief Prioritize explicit preview requests over speculative visible-row thumbnails.
 * @param desktop Active desktop.
 * @param slot Per-request lifetime, released on recycle or navigation.
 * @param path Absolute path to read.
 * @param version Immutable snapshot or zero.
 * @param edge Output pixel ceiling, zero for UTF-8.
 * @param immediate True for an explicit preview command.
 * @param finish Owner-thread callback, invoked only for the original request.
 */
void Schedule(
    Desktop&                              desktop,
    const Panel&                          slot,
    const std::string&                    path,
    std::int64_t                          version,
    int                                   edge,
    bool                                  immediate,
    std::function<void(Group&, Content&)> finish) {
    auto reader = desktop.disk_->directory_.Borrow();
    if (!reader) {
        return;
    }
    const auto target = std::weak_ptr(slot);
    const auto origin = desktop.app_.GetTaskRunner();
    auto       request =
        [reader, target, origin, path, version, edge, immediate, finish = std::move(finish)] {
            if (target.expired()) {
                return;
            }
            static const auto selected = Common::TaskThread::Start(4);
            static const auto rows     = Common::TaskThread::Start(24);
            const auto&       queue    = edge == 160 ? rows : selected;
            const bool        posted =
                queue &&
                queue.GetValue()->TryPost(
                    [reader, target, origin, path, version, edge, immediate, finish] {
                        if (target.expired()) {
                            return;
                        }
                        auto content =
                            ReadContent(reader, path, version, edge, !edge && !immediate);
                        if (!target.expired()) {
                            (void)origin.TryPost(
                                Common::SequencedTaskRunner::Task(
                                    [target, finish, content = std::move(content)]() mutable {
                                        if (auto host = target.lock()) {
                                            finish(*host, content);
                                        }
                                    }));
                        }
                    });
            if (!posted && immediate) {
                if (auto host = target.lock()) {
                    Content unavailable;
                    finish(*host, unavailable);
                }
            }
        };
    if (immediate) {
        request();
    } else {
        (void)desktop.app_.StartTimer(std::chrono::milliseconds(75), false, std::move(request));
    }
}

}  // namespace

/**
 * @brief Start a bounded file preview for a recycled row or selected file.
 * @param desktop Active desktop.
 * @param slot Unique owner of this binding, replaced on recycle.
 * @param path Absolute file name at the chosen version.
 * @param version Zero for live or a retained snapshot.
 * @param caption Optional metadata line to receive source dimensions.
 */
void FileArtwork(
    Desktop&           desktop,
    const Panel&       slot,
    const std::string& path,
    std::int64_t       version,
    const Label&       caption) {
    const auto icon  = FileIcon(path);
    const bool photo = icon == "files/photo.svg";
    if (!photo && (!caption || !TextCandidate(icon))) {
        return;
    }
    Schedule(
        desktop,
        slot,
        path,
        version,
        photo ? (caption ? 576 : 160) : 0,
        false,
        [label = std::weak_ptr(caption), motion = desktop.Motion()](Group& host, Content& content) {
            PaintContent(host, content, label.lock(), false, motion);
        });
}

/**
 * @brief Open a read-only file preview with a native export action.
 * @param desktop Active desktop.
 * @param path Absolute live or historical file name.
 * @param version Zero for live or a retained snapshot.
 */
void PreviewFile(Desktop& desktop, const std::string& path, std::int64_t version) {
    auto& directory = desktop.disk_->directory_;
    if (desktop.page_ == Page::HISTORY && version && desktop.Owner() == desktop.window_ &&
        !directory.Find(desktop.selected_)) {
        const auto status = directory.Attach(
            desktop.disk_->Catalog(), desktop.disk_->Connection(), desktop.selected_);
        if (status != Status::SUCCESS) {
            desktop.Refresh(Explain(status));
            return;
        }
    }
    auto* workspace = directory.Find(desktop.selected_);
    if (!workspace || directory.Loading() || desktop.Owner() != desktop.window_) {
        return;
    }
    Strata::Version info;
    const auto      result =
        version ? workspace->At(version).Stat(path, info) : workspace->Stat(path, info);
    if (result != Status::SUCCESS) {
        desktop.Refresh(Explain(result));
        return;
    }

    const auto icon  = FileIcon(path);
    const bool photo = icon == "files/photo.svg";
    const bool text  = TextCandidate(icon);
    desktop.pending_preview_.reset();
    if (!photo && !text) {
        Content unavailable;
        ShowFile(desktop, path, version, info.size_, unavailable, IsMedia(icon) ? &info : nullptr);
        return;
    }
    desktop.pending_preview_ = std::make_shared<Group>();
    Schedule(
        desktop,
        desktop.pending_preview_,
        path,
        version,
        photo ? 1420 : 0,
        true,
        [&desktop,
         path,
         version,
         size     = info.size_,
         page     = desktop.page_,
         selected = desktop.revision_](Group&, Content& content) {
            desktop.pending_preview_.reset();
            if (desktop.page_ == page && desktop.revision_ == selected &&
                desktop.Owner() == desktop.window_ && !desktop.window_->IsClosed()) {
                ShowFile(desktop, path, version, size, content);
            }
        });
}

}  // namespace XOS::PocketFolder
