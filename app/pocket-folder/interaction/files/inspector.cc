/**
 * @file inspector.cc
 * @brief Display a read-only preview and a timeline anchored to the selected file.
 */

#include "../../biz/history/version-log.h"
#include "inspector.h"
#include "preview.h"
#include "media-preview.h"
#include "file-icon.h"
#include "actions.h"
#include "../dialog/modal.h"
#include "../main/pages.h"
#include "../shared/browser.h"
#include "../shared/version-rail.h"
#include "../shared/virtual-list.h"
#include "../../biz/storage/preview.h"

#include <common/thread/task-thread.h>

namespace XOS::PocketFolder {

namespace {

/**
 * @brief One newest-first set of retained revisions for the same file identity.
 */
using Records = std::vector<Strata::FileVersion>;

/**
 * @brief Present all retained names and independent preview and export actions.
 * @param desktop Active file browser.
 * @param path Current or historical name.
 * @param version Identity anchor, zero for live files.
 */
void Versions(Desktop& desktop, const std::string& path, std::int64_t version) {
    auto         records  = std::make_shared<Records>();
    std::int64_t baseline = 0;
    const auto   result   = desktop.disk_->Use(desktop.selected_, [&](Workspace& workspace) {
        bool       changed = false;
        const auto state   = workspace.GetVersionState(changed, baseline);
        return state == Status::SUCCESS ? FileRecords(workspace, path, version, *records) : state;
    });
    auto         form     = Form(Text("fileHistory"));
    Subject(*form, "icons/FileClock.svg", path, desktop.selected_);
    if (result != Status::SUCCESS || records->empty()) {
        Paragraph(
            *form,
            result == Status::SUCCESS || result == Status::NOT_FOUND ? Text("emptyFile")
                                                                     : Explain(result));
    } else {
        auto area = Box(*form);
        area->SetAttribute(
            "height", std::to_string(std::min<std::size_t>(300, records->size() * 54)));
        (void)VirtualList(
            *area,
            records->size(),
            54,
            desktop.Motion(),
            [] {
                auto row = std::make_shared<Group>();
                Style(
                    *row,
                    {
                        {    "flex-direction",    "row"},
                        {       "align-items", "center"},
                        {               "gap",      "8"},
                        {     "corner-radius",      "8"},
                        {"padding-horizontal",      "8"}
                });
                auto rail = std::make_shared<VersionRail>();
                rail->SetSize(SkSize::Make(40, 54));
                row->AddChild(rail);
                auto lines = Box(*row, 2);
                Grow(*lines);
                Line(*lines, "");
                Line(*lines, "", 12, kQuiet);
                RowAction(*row, "", {}, false, 48);
                auto download = Act(*row, "", {}, kControl, "Download");
                Style(
                    *download,
                    {
                        {              "width",           "32"},
                        {            "padding",            "4"},
                        {"accessibility-label", Text("export")}
                });
                return row;
            },
            [records, &desktop, baseline, version](UI::Element& element, std::size_t index) {
                const auto& file  = records->at(index);
                const auto  id    = file.snapshot_.version_;
                const auto& cells = static_cast<Group&>(element).GetChildren();
                static_cast<VersionRail&>(*cells[0]).Bind(
                    index ? VersionInk((*records)[index - 1].snapshot_.version_)
                          : SK_ColorTRANSPARENT,
                    index + 1 < records->size()
                        ? VersionInk((*records)[index + 1].snapshot_.version_)
                        : SK_ColorTRANSPARENT,
                    id == baseline,
                    id == version,
                    id);
                const auto& lines   = static_cast<Group&>(*cells[1]).GetChildren();
                const auto  caption = VersionCaption(file.snapshot_);
                const auto  title =
                    "v" + std::to_string(id) + "    " + (caption.empty() ? Text("saved") : caption);
                static_cast<UI::Label&>(*lines[0]).SetText(title);
                static_cast<UI::Label&>(*lines[0]).SetTextColor(VersionInk(id));
                static_cast<UI::Label&>(*lines[1]).SetText(
                    ShortDate(file.snapshot_.time_) + "  ·  " + Size(file.info_.size_) + "  ·  " +
                    file.path_);
                auto& preview = static_cast<UI::Button&>(*cells[2]);
                preview.SetAttribute("accessibility-label", Text("previewFile") + " " + title);
                preview.SetAttribute("id", "history-preview-" + std::to_string(index));
                preview.SetOnClick([&desktop, id, name = file.path_] {
                    desktop.modal_->Close();
                    PreviewFile(desktop, name, id);
                });
                auto& button = static_cast<UI::Button&>(*cells[3]);
                button.SetAttribute("id", "history-export-" + std::to_string(index));
                button.SetOnClick(
                    [&desktop, id, name = file.path_] { ExportEntry(desktop, name, id); });
            });
    }
    Paragraph(*form, Text("fileHistoryGuide"))->SetAttribute("min-height", "38");
    (void)Present(desktop, form, Text("fileHistory"), Text("done"), [] { return std::string{}; });
}

/**
 * @brief Resolve the first three saved versions after the selection settles.
 * @param desktop Current desktop whose UI runner receives the result.
 * @param list Timeline destination, discarded on reselection.
 * @param path Selected absolute name.
 * @param version Snapshot identity anchor or zero.
 */
void RecentFiles(
    Desktop&           desktop,
    const Panel&       list,
    const std::string& path,
    std::int64_t       version) {
    auto reader = desktop.disk_->directory_.Borrow();
    if (!reader) {
        return;
    }
    auto       loading = Line(*list, Text("changing"), 12, kQuiet);
    const auto target  = std::weak_ptr(list);
    const auto origin  = desktop.app_.GetTaskRunner();
    (void)desktop.app_.StartTimer(
        std::chrono::milliseconds(75),
        false,
        [&desktop, reader, target, origin, path, version, hint = std::weak_ptr(loading)] {
            if (target.expired()) {
                return;
            }
            static const auto worker = Common::TaskThread::Start(3);
            const bool        queued =
                worker &&
                worker.GetValue()->TryPost([&desktop, reader, target, origin, path, version] {
                    Records      records;
                    std::int64_t baseline = 0;
                    Status       result   = Status::NOT_OPEN;
                    if (target.expired() || !reader([&](Workspace& workspace) {
                            bool changed = false;
                            result       = workspace.GetVersionState(changed, baseline);
                            if (result == Status::SUCCESS) {
                                result = FileRecords(workspace, path, version, records);
                            }
                        })) {
                        return;
                    }
                    if (records.size() > 3) {
                        records.resize(3);
                    }
                    (void)origin.TryPost(
                        Common::SequencedTaskRunner::Task(
                            [&desktop, target, result, baseline, records = std::move(records)] {
                                auto host = target.lock();
                                if (!host) {
                                    return;
                                }
                                (void)host->RemoveChild(*host->GetChildren().front());
                                if (result != Status::SUCCESS || records.empty()) {
                                    Paragraph(
                                        *host,
                                        result == Status::NOT_FOUND || result == Status::SUCCESS
                                            ? Text("emptyFile")
                                            : Explain(result));
                                    return;
                                }
                                for (std::size_t i = 0; i < records.size(); ++i) {
                                    const auto& file = records[i];
                                    auto        row  = RevisionRow(
                                        *host,
                                        file.snapshot_,
                                        i,
                                        records.size(),
                                        file.snapshot_.version_ == baseline);
                                    const auto id = file.snapshot_.version_;
                                    RowAction(
                                        *row,
                                        Text("previewFile") + " v" + std::to_string(id),
                                        [&desktop, id, name = file.path_] {
                                            PreviewFile(desktop, name, id);
                                        })
                                        ->SetAttribute("id", "past-file-" + std::to_string(i));
                                }
                            }));
                });
            if (!queued) {
                if (auto label = hint.lock()) {
                    label->SetText(Explain(Status::BUSY));
                }
            }
        });
}

/**
 * @brief Align labels and values with right-side ellipsis for long paths.
 * @param parent Inspector column.
 * @param key Localized caption.
 * @param value Resolved entry property.
 */
void Pair(Group& parent, const std::string& key, const std::string& value) {
    auto row = Box(parent, 8, true);
    row->SetAttribute("height", "24");
    Line(*row, key, 12, kQuiet);
    auto detail = Line(*row, value, 12);
    Grow(*detail);
    detail->SetAttribute("text-align", "right");
}

}  // namespace

/**
 * @brief Replace the file inspector without rebuilding the directory.
 * @param desktop Active desktop.
 * @param slot Inspector host.
 * @param index Absolute directory index before filtering.
 */
void InspectFile(Desktop& desktop, Group& slot, std::size_t index) {
    if (!slot.GetChildren().empty()) {
        (void)slot.RemoveChild(*slot.GetChildren().front());
    }
    auto& directory = desktop.disk_->directory_;
    auto* workspace = directory.Find(desktop.selected_);
    if (!workspace || directory.Loading() || index >= directory.Names().size()) {
        return;
    }
    const auto&     name    = directory.Names()[index];
    const auto      path    = desktop.folder_ == "/" ? "/" + name : desktop.folder_ + "/" + name;
    const auto      version = desktop.version_;
    Strata::Version info;
    const auto      result =
        version ? workspace->At(version).Stat(path, info) : workspace->Stat(path, info);
    const bool folder = result == Status::SUCCESS && (info.mode_ & 0170000) == 0040000;
    const auto icon   = folder ? "images/detail.svg" : FileIcon(name, result != Status::SUCCESS);
    auto       panel  = Box(slot);
    Grow(*panel);
    Style(
        *panel,
        {
            {  "padding-left", "19"},
            { "padding-right", "18"},
            {"padding-bottom", "15"}
    });
    auto header = Box(*panel, 6, true);
    header->SetAttribute("height", "39");
    Grow(*Line(*header, Text("fileDetails"), 13, kQuiet));
    auto hide = Act(*header, "", [&desktop] { desktop.ToggleDetails(); }, kCanvas, "X");
    Style(
        *hide,
        {
            {"accessibility-label", Text("exitDetails")},
            {              "width",                "28"},
            {            "padding",                 "4"}
    });
    auto content = Scroll(*panel);
    content->SetAttribute("padding-right", "0");
    auto preview = Box(*content);
    Style(
        *preview,
        {
            {       "height", "134"},
            {"corner-radius",  "10"}
    });
    preview->SetBackground(0xff161616);
    auto image = Box(*preview);
    image->SetSize("100%", "100%");
    Style(
        *image,
        {
            {    "align-items", "center"},
            {"justify-content", "center"}
    });
    if (!IsMedia(icon)) {
        Art(*image, icon, folder ? 120 : 70);
    }
    auto title = Line(*content, name, 18);
    title->SetAttribute("font-weight", "500");
    Style(
        *title,
        {
            {"margin-top",         "14"},
            {        "id", "file-title"}
    });
    auto caption = Line(
        *content,
        result != Status::SUCCESS ? Explain(result)
        : folder                  ? Text("directory")
                                  : FileKind(icon) + " · " + Size(info.size_),
        12,
        kQuiet);
    Style(
        *caption,
        {
            {   "margin-top",         "5"},
            {"margin-bottom",        "12"},
            {           "id", "file-meta"}
    });
    if (IsMedia(icon)) {
        PreviewMedia(desktop, *image, path, version, info, false);
    } else if (result == Status::SUCCESS) {
        if (!folder) {
            FileArtwork(desktop, image, path, version, caption);
        }
        auto glyph = Box(*preview);
        Style(
            *glyph,
            {
                {       "position", "absolute"},
                {          "right",       "10"},
                {         "bottom",       "10"},
                {          "width",       "28"},
                {         "height",       "28"},
                {  "corner-radius",        "7"},
                {    "align-items",   "center"},
                {"justify-content",   "center"}
        });
        glyph->SetBackground(0x88000000);
        Art(*glyph, folder ? "icons/FolderOpen.svg" : "icons/Expand.svg", 15);
        RowAction(
            *preview,
            Text(folder ? "open" : "previewFile"),
            [&desktop, path, version, folder] {
                if (folder) {
                    Browse(desktop, version, path);
                } else {
                    PreviewFile(desktop, path, version);
                }
            })
            ->SetAttribute("id", "preview-file");
    }
    Pair(
        *content,
        Text("fileLocation"),
        desktop.selected_ + (desktop.folder_ == "/" ? "" : desktop.folder_));
    Pair(*content, Text("fileModified"), result == Status::SUCCESS ? ShortDate(info.time_) : "—");
    Box(*content)->SetAttribute("height", "11");
    Rule(*content);
    if (!folder) {
        auto row = Box(*content, 6, true);
        row->SetAttribute("height", "39");
        Grow(*Line(*row, Text("fileHistory")));
        auto all = Act(
            *row,
            Text("filePast"),
            [&desktop, path, version] { Versions(desktop, path, version); },
            kCanvas,
            "ChevronRight");
        all->SetTextColor(kLink);
        Style(
            *all,
            {
                {                "id", "file-history"},
                {     "icon-position",     "trailing"},
                {         "icon-size",           "13"},
                {         "font-size",           "12"},
                {"padding-horizontal",            "0"}
        });
        RecentFiles(desktop, Box(*content), path, version);
    }
    auto actions = Box(*panel, 8);
    actions->SetAttribute("margin-top", "9");
    if (result == Status::SUCCESS) {
        if (folder) {
            Act(
                *actions,
                Text("open"),
                [&desktop, version, path] { Browse(desktop, version, path); },
                kControl,
                "FolderOpen");
        } else {
            Act(
                *actions,
                Text("export"),
                [&desktop, version, path] { ExportEntry(desktop, path, version); },
                kControl,
                "Download")
                ->SetAttribute("id", "export-file");
        }
        if (!version) {
            EntryActions(desktop, *actions, name, folder);
        }
    }
    Reveal(*panel, desktop.Motion());
}

}  // namespace XOS::PocketFolder
