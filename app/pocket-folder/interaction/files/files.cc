/**
 * @file files.cc
 * @brief Virtualize live and retained file lists and grids with one selection model.
 */

#include "file-row.h"
#include "actions.h"
#include "file-icon.h"
#include "inspector.h"
#include "preview.h"
#include "../main/pages.h"
#include "../main/sliding-pane.h"
#include "../shared/browser.h"
#include "../shared/hairline.h"
#include "../shared/motion.h"
#include "../shared/virtual-list.h"
#ifdef __APPLE__
#include "../../platform/finder-import.h"
#endif

#include <algorithm>
#include <utility>

namespace XOS::PocketFolder {

namespace {

/**
 * @brief Selection and filtered directory offsets shared by visible rows and search.
 * @details Model callbacks keep a weak list so removing the page releases all rows.
 */
struct Listing {
    /**
     * @brief Directory offsets for a nonempty query only.
     */
    std::vector<std::size_t> matches_;

    /**
     * @brief Visible file count, selection and files per virtual row.
     */
    std::size_t count_ = 0, selected_ = 0, columns_ = 1;

    /**
     * @brief Row stride in logical pixels.
     */
    int height_ = 54;

    /**
     * @brief Virtual viewport and optional inspector host.
     */
    std::weak_ptr<UI::ListView> list_;
    Panel                       slot_;

    /**
     * @brief First activation time, reset on keyboard or filter changes.
     */
    std::chrono::steady_clock::time_point click_;

    /**
     * @brief Resolve an index without allocating an identity vector.
     * @param i Visible file position.
     * @return Absolute offset or npos outside the filtered set.
     */
    [[nodiscard]] std::size_t Index(std::size_t i) const {
        return i >= count_ ? std::string::npos : matches_.empty() ? i : matches_[i];
    }

    /**
     * @brief Update just the old and new rows and keep keyboard selection visible.
     * @param desktop Active desktop.
     * @param i Requested file offset.
     * @param keyboard True for keyboard navigation.
     */
    void Select(Desktop& desktop, std::size_t i, bool keyboard) {
        auto       list  = list_.lock();
        auto&      data  = desktop.disk_->directory_;
        const auto index = Index(i);
        if (!list || data.Loading() || index >= data.Names().size()) {
            return;
        }
        desktop.file_selection_ = data.Names()[index];
        const auto previous     = std::exchange(selected_, i);
        if (previous != i) {
            desktop.pending_preview_.reset();
            if (previous / columns_ != i / columns_) {
                (void)list->RefreshItem(previous / columns_);
            }
            (void)list->RefreshItem(i / columns_);
            if (desktop.details_ && slot_) {
                InspectFile(desktop, *slot_, index);
            }
        }
        if (keyboard) {
            click_              = {};
            const double top    = static_cast<double>(i / columns_) * height_;
            const double bottom = top + height_ - list->GetBounds().height();
            if (top < list->GetScrollOffset()) {
                list->ScrollTo(top);
            } else if (bottom > list->GetScrollOffset()) {
                list->ScrollTo(bottom);
            }
        }
    }

    /**
     * @brief Resolve a row again before opening so a stale folder never becomes a file.
     * @param desktop Active desktop.
     * @param i Visible index.
     */
    void Open(Desktop& desktop, std::size_t i) {
        auto&      directory = desktop.disk_->directory_;
        auto*      workspace = directory.Find(desktop.selected_);
        const auto index     = Index(i);
        if (!workspace || directory.Loading() || index >= directory.Names().size()) {
            return;
        }
        const auto&     name = directory.Names()[index];
        const auto      path = desktop.folder_ == "/" ? "/" + name : desktop.folder_ + "/" + name;
        const auto      version = desktop.version_;
        Strata::Version info;
        const auto      result =
            version ? workspace->At(version).Stat(path, info) : workspace->Stat(path, info);
        if (result != Status::SUCCESS) {
            desktop.Refresh(Explain(result));
        } else if ((info.mode_ & 0170000) == 0040000) {
            Browse(desktop, version, path);
        } else {
            PreviewFile(desktop, path, version);
        }
    }
};

/**
 * @brief Reuse a complete viewport row across arbitrary scroll jumps.
 * @param columns Number of cells, one for the table.
 * @return Row unattached to the virtual list.
 */
Panel CreateRow(std::size_t columns) {
    if (columns == 1) {
        return std::make_shared<FileRow>();
    }
    auto row = std::make_shared<Group>();
    Style(
        *row,
        {
            {"flex-direction",    "row"},
            {           "gap",      "8"},
            {   "align-items", "center"}
    });
    for (std::size_t i = 0; i < columns; ++i) {
        /*
         * Reserve a full column even when its tile is hidden on the final row.
         */
        auto slot = Box(*row, 0, true);
        Grow(*slot);
        slot->SetAttribute("height", "147");
        slot->AddChild(std::make_shared<FileRow>(true));
    }
    return row;
}

/**
 * @brief Resolve only visible metadata and cancel photos by replacing their target.
 * @param desktop File browser session.
 * @param model Virtualized directory state.
 * @param row Row or grid tile.
 * @param i Filtered file offset.
 */
void BindCell(
    Desktop&                        desktop,
    const std::shared_ptr<Listing>& model,
    FileRow&                        row,
    std::size_t                     i) {
    auto&      data      = desktop.disk_->directory_;
    const auto index     = model->Index(i);
    auto*      workspace = data.Find(desktop.selected_);
    if (!workspace || data.Loading() || index >= data.Names().size()) {
        row.SetVisible(false);
        return;
    }
    row.SetVisible(true);
    const auto&     name    = data.Names()[index];
    const auto      path    = desktop.folder_ == "/" ? "/" + name : desktop.folder_ + "/" + name;
    const auto      version = desktop.version_;
    Strata::Version info;
    const auto      result =
        version ? workspace->At(version).Stat(path, info) : workspace->Stat(path, info);
    const bool folder = result == Status::SUCCESS && (info.mode_ & 0170000) == 0040000;
    const auto art    = folder ? "images/folder.svg" : FileIcon(name, result != Status::SUCCESS);
    row.Bind(
        name,
        art,
        result != Status::SUCCESS ? Explain(result)
        : folder                  ? "—"
                                  : Size(info.size_),
        [&desktop, model, i] {
            const auto now = std::chrono::steady_clock::now();
            const bool open =
                model->selected_ == i && now - model->click_ < std::chrono::milliseconds(450);
            model->click_ = now;
            model->Select(desktop, i, false);
            if (open) {
                model->click_ = {};
                model->Open(desktop, i);
            }
        },
        result == Status::SUCCESS ? ShortDate(info.time_) : "—",
        i == model->selected_,
        [&desktop, model, i] {
            model->Select(desktop, i, false);
            model->Open(desktop, i);
        });
    if (art == "files/photo.svg" && info.size_ <= 4 * 1024 * 1024) {
        if (auto slot = row.Photo()) {
            FileArtwork(desktop, slot, path, version);
        }
    }
}

/**
 * @brief Keep IME composition intact while navigating filtered results.
 * @param desktop Active desktop.
 * @param model Current directory model.
 * @param filter Shared search and clear action.
 */
void FileKeys(
    Desktop&                                       desktop,
    const std::shared_ptr<Listing>&                model,
    const std::function<void(const std::string&)>& filter) {
    desktop.search_->AddEventListener(
        "key-command", [&desktop, model, filter](UI::ViewEvent& event) {
            auto& input = static_cast<UI::TextField&>(event.GetTarget());
            if (input.HasMarkedText() || desktop.Owner() != desktop.window_) {
                return;
            }
            const auto command = std::get<UI::TextCommand>(event.GetValue());
            if (command == UI::TextCommand::ESCAPE && !desktop.file_query_.empty()) {
                event.PreventDefault();
                (void)input.SetText("");
                filter("");
            } else if (model->count_) {
                if (command == UI::TextCommand::ENTER) {
                    event.PreventDefault();
                    model->Open(desktop, model->selected_);
                } else if (command == UI::TextCommand::UP || command == UI::TextCommand::DOWN) {
                    event.PreventDefault();
                    const auto i = model->selected_;
                    if (command == UI::TextCommand::DOWN) {
                        model->Select(
                            desktop, std::min(i + model->columns_, model->count_ - 1), true);
                    } else {
                        model->Select(
                            desktop, i >= model->columns_ ? i - model->columns_ : 0, true);
                    }
                }
            }
        });
}

}  // namespace

/**
 * @brief Show the selected folder.
 * @param desktop Current desktop.
 * @param version Immutable view or zero for live content.
 * @param folder Absolute workspace path.
 * @param label Optional saved title when entering from the history page.
 */
void Browse(Desktop& desktop, std::int64_t version, std::string folder, std::string_view label) {
    auto& disk = *desktop.disk_;
    if (disk.directory_.Loading()) {
        return;
    }
    if (desktop.version_ != version || desktop.page_ != Page::FILES || desktop.folder_ != folder) {
        desktop.file_query_.clear();
        desktop.file_selection_.clear();
    }
    if (desktop.version_ != version || desktop.page_ != Page::FILES || !label.empty()) {
        desktop.file_revision_label_ = label;
    }
    desktop.version_ = version;
    desktop.folder_  = std::move(folder);
    disk.directory_.Start(
        disk.Catalog(), disk.Connection(), desktop.selected_, desktop.folder_, version);
    desktop.Go(Page::FILES);
}

#ifdef __APPLE__
/**
 * @brief Accept Finder copies only in the current writable directory. Resolve and read the
 * host paths on its transfer worker so a large selection never walks the tree on the UI thread.
 * @param desktop Current desktop.
 * @param pane Live file list or grid, including its empty state.
 */
static void AcceptFinderCopies(Desktop& desktop, Group& pane) {
    pane.SetAcceptsFileDrop(true);
    pane.AddEventListener(
        "file-drop",
        [&desktop, disk = desktop.disk_, name = desktop.selected_, folder = desktop.folder_](
            UI::ViewEvent& event) {
            const auto* files = std::get_if<UI::FileDropEvent>(&event.GetValue());
            if (!files || files->paths_.empty() || desktop.Owner() != desktop.window_ ||
                desktop.page_ != Page::FILES || desktop.version_ || desktop.disk_ != disk ||
                desktop.selected_ != name || desktop.folder_ != folder ||
                disk->directory_.Loading() || !disk->directory_.Find(name)) {
                event.PreventDefault();
                return;
            }
            std::filesystem::path driver;
            if (disk->MountCount()) {
                driver = disk->Connection()->DriverTarget();
            }
            const auto status = disk->directory_.Transfer(
                folder,
                0,
                [folder, driver, backing = disk->Path(), paths = files->paths_](Workspace& space) {
                    return Platform::ImportFinderItems(space, folder, paths, backing, driver);
                });
            if (status != Status::SUCCESS) {
                event.PreventDefault();
                desktop.Refresh(Explain(status));
                return;
            }
            desktop.file_query_.clear();
            desktop.Refresh();
        });
}
#endif

/**
 * @brief Show the live or historical directory.
 * @param desktop Current desktop.
 * @param body Interior pane.
 */
void Files(Desktop& desktop, Group& body) {
    Style(
        body,
        {
            {"padding", "0"}
    });
    auto layout = Box(body, 0, true);
    Grow(*layout);
    auto main = Box(*layout);
    Grow(*main);
    Style(
        *main,
        {
            {            "height", "100%"},
            {"padding-horizontal",   "20"}
    });
    auto title = Box(*main, 8, true);
    title->SetAttribute("height", "66");
    Grow(*Line(
        *title,
        desktop.folder_ == "/" ? desktop.selected_
                               : desktop.folder_.substr(desktop.folder_.rfind('/') + 1),
        20));
    BrowserModes(desktop, *title);
    Act(
        *title,
        Text(desktop.version_ ? "toLive" : "back"),
        [&desktop] {
            if (desktop.version_) {
                Browse(desktop, 0, "/");
            } else {
                desktop.Go(Page::SPACES);
            }
        },
        kControl,
        "ArrowLeft");
    Button save;
    if (!desktop.version_) {
        save = Act(
            *title, Text("save"), [&desktop] { VersionDialog(desktop); }, kAccent, "CirclePlus");
        save->SetAttribute("id", "save-version");
        save->SetEnabled(false);
    }
    auto line = Box(*main, 3, true);
    Style(
        *line,
        {
            {"padding-horizontal",  "8"},
            {            "height", "37"},
            {     "corner-radius",  "7"}
    });
    line->SetBackground(kPaper);
    if (desktop.folder_ != "/") {
        Act(
            *line,
            "",
            [&desktop] {
                auto parent = desktop.folder_.substr(0, desktop.folder_.rfind('/'));
                Browse(desktop, desktop.version_, parent.empty() ? "/" : parent);
            },
            kControl,
            "ArrowLeft")
            ->SetAttribute("accessibility-label", Text("up"));
    } else {
        Art(*line, desktop.version_ ? "icons/LockKeyhole.svg" : "icons/FolderOpen.svg", 15);
    }
    auto path = desktop.folder_;
    if (desktop.version_) {
        const auto& label = desktop.file_revision_label_;
        path              = Text("fileRead") + "    v" + std::to_string(desktop.version_) +
               (label.empty() ? "" : " · " + label) + (path == "/" ? "" : "   " + path);
        Style(
            *line,
            {
                {            "height", "41"},
                {"padding-horizontal", "14"},
                {               "gap",  "8"},
                {     "margin-bottom",  "9"}
        });
        line->SetBackground(0xff1c2025);
        line->SetPhysicalBorder(1, 0xff26374b);
    }
    Grow(*Line(*line, path, 13, desktop.version_ ? kLink : kInk));
    auto& directory = desktop.disk_->directory_;
    if (directory.Loading()) {
        Line(*main, Text("changing"), 13, kQuiet);
        return;
    }
    if (desktop.version_) {
        auto history = Act(
            *line,
            Text("filePrevious"),
            [&desktop] {
                desktop.revision_ = desktop.version_;
                desktop.Go(Page::HISTORY);
            },
            kSidebar,
            "History");
        history->SetTextColor(kLink);
        Style(
            *history,
            {
                {                "id", "return-history"},
                {         "font-size",             "12"},
                {         "icon-size",             "13"},
                {"padding-horizontal",              "1"}
        });
    } else if (directory.Result() == Status::SUCCESS) {
        AddFileActions(desktop, *line);
    }
    if (directory.TransferResult() != Status::SUCCESS) {
        Line(*main, Explain(directory.TransferResult()), 13, kRisk);
#ifdef __APPLE__
        if (!desktop.version_) {
            Line(*main, Text("transferIncomplete"), 12, kQuiet);
        }
#endif
    }

    if (!desktop.version_ || directory.Result() != Status::SUCCESS) {
        auto reload = Act(
            *line,
            "",
            [&desktop] { Browse(desktop, desktop.version_, desktop.folder_); },
            kPaper,
            "RefreshCw");
        Style(
            *reload,
            {
                {"accessibility-label", Text("refresh")},
                {              "width",            "28"},
                {            "padding",             "4"}
        });
    }
    if (directory.Result() != Status::SUCCESS || !directory.Find(desktop.selected_)) {
        Line(*main, Explain(directory.Result()), 13, kRisk);
        return;
    }
#ifdef __APPLE__
    if (!desktop.version_) {
        AcceptFinderCopies(desktop, *main);
    }
#endif
    const auto total    = directory.Names().size();
    desktop.file_count_ = std::make_shared<UI::Label>();
    desktop.file_count_->SetFontSize(12);
    desktop.file_count_->SetTextColor(kQuiet);
    desktop.file_count_->SetText("0 " + Text("fileItems"));
    if (!desktop.version_) {
        const auto status = directory.Find(desktop.selected_)->HasChanges(desktop.file_changed_);
        save->SetEnabled(status == Status::SUCCESS && desktop.file_changed_);
        if (status != Status::SUCCESS) {
            Line(*main, Explain(status), 12, kRisk);
        }
    }
    if (!total) {
        auto empty = Box(*main, 10);
        Grow(*empty);
        Style(
            *empty,
            {
                {    "align-items", "center"},
                {"justify-content", "center"}
        });
        Art(*empty, "images/folder.svg", 70);
        Line(*empty, Text("empty"), 13, kQuiet);
#ifdef __APPLE__
        if (!desktop.version_) {
            Line(*empty, Text("finderDrop"), 12, kQuiet);
        }
#endif
        return;
    }
    if (!desktop.grid_) {
        auto heading = Box(*main, 8, true);
        Style(
            *heading,
            {
                {            "height", "35"},
                {"padding-horizontal", "10"}
        });
        auto name = Line(*heading, Text("filename"), 12, kQuiet);
        Grow(*name);
        name->SetAttribute("min-width", "136");
        Line(*heading, Text("fileModified"), 12, kQuiet)->SetAttribute("width", "129");
        Line(*heading, Text("size"), 12, kQuiet)->SetAttribute("width", "93");
        Line(*heading, Text("fileType"), 12, kQuiet)->SetAttribute("width", "53");
        for (const auto& cell : heading->GetChildren()) {
            cell->SetAttribute("flex-shrink", "1");
        }
        Box(*heading)->SetAttribute("width", "25");
        Rule(*main);
        if (!desktop.version_) {
            Box(*main)->SetAttribute("height", "4");
        }
    }
    auto model = std::make_shared<Listing>();
    if (desktop.grid_) {
        model->columns_ = desktop.details_ ? 3 : 5;
        model->height_  = 155;
    }
    model->slot_    = AddInspector(desktop, *layout);
    const auto pane = desktop.inspector_pane_.lock();
    auto       none = Line(*main, Text("noFile"), 13, kQuiet);
    auto       list = VirtualList(*main, 0, model->height_, desktop.Motion(), {}, {});
    if (!list) {
        return;
    }
    Style(
        *list,
        {
            {              "id", "file-viewport"},
            {"scrollbar-gutter",        "stable"},
            {    "margin-right",           "-12"}
    });
    if (desktop.grid_) {
        Style(
            *list,
            {
                {  "margin-top",   "1"},
                { "margin-left",   "1"},
                {"margin-right", "-11"}
        });
    }
    model->list_ = list;
    /*
     * Changing the number of grid columns reuses the filtered indices. In particular,
     * folding the inspector must not scan a large directory on every animation frame.
     */
    auto arrange = [&desktop, model] {
        auto  owner = model->list_.lock();
        auto& data  = desktop.disk_->directory_;
        if (!owner || data.Loading()) {
            return;
        }
        const auto count   = model->count_;
        const auto columns = model->columns_;
        const auto rows    = (count + columns - 1) / columns;
        (void)owner->SetItems(
            rows,
            [columns] { return CreateRow(columns); },
            [&desktop, model, columns](UI::Element& element, std::size_t row) {
                if (columns == 1) {
                    BindCell(desktop, model, static_cast<FileRow&>(element), row);
                    return;
                }
                const auto& cells = static_cast<Group&>(element).GetChildren();
                for (std::size_t i = 0; i < columns; ++i) {
                    const auto& slot = static_cast<Group&>(*cells[i]);
                    BindCell(
                        desktop,
                        model,
                        static_cast<FileRow&>(*slot.GetChildren().front()),
                        row * columns + i);
                }
            });
        owner->SetAccessibleRows([&data, model, columns](std::size_t row) {
            std::string label;
            if (!data.Loading()) {
                for (std::size_t i = 0; i < columns; ++i) {
                    const auto index = model->Index(row * columns + i);
                    if (index < data.Names().size()) {
                        if (!label.empty()) {
                            label += ", ";
                        }
                        label += data.Names()[index];
                    }
                }
            }
            return label;
        });
        owner->ScrollToIndex(model->selected_ / columns);
    };
    pane->SetOnPresentationChanged([&desktop, model, arrange](bool shown) {
        if (desktop.grid_) {
            const std::size_t columns = shown ? 3 : 5;
            if (columns != model->columns_) {
                model->columns_ = columns;
                arrange();
            }
        }
        if (shown && model->count_) {
            InspectFile(desktop, *model->slot_, model->Index(model->selected_));
        }
    });
    auto filter = [&desktop, model, none, pane, arrange](const std::string& query) {
        auto  owner = model->list_.lock();
        auto& data  = desktop.disk_->directory_;
        if (!owner || data.Loading()) {
            return;
        }
        desktop.pending_preview_.reset();
        desktop.file_query_ = query;
        if (desktop.clear_search_) {
            desktop.clear_search_->SetVisible(!query.empty());
        }
        const auto& names = data.Names();
        model->matches_.clear();
        model->selected_ = 0;
        if (!query.empty()) {
            const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c + 32 : int(c); };
            for (std::size_t i = 0; i < names.size(); ++i) {
                if (std::search(
                        names[i].begin(),
                        names[i].end(),
                        query.begin(),
                        query.end(),
                        [lower](char a, char b) { return lower(a) == lower(b); }) !=
                    names[i].end()) {
                    if (names[i] == desktop.file_selection_) {
                        model->selected_ = model->matches_.size();
                    }
                    model->matches_.push_back(i);
                }
            }
        } else if (!desktop.file_selection_.empty()) {
            const auto match = std::find(names.begin(), names.end(), desktop.file_selection_);
            if (match != names.end()) {
                model->selected_ = static_cast<std::size_t>(match - names.begin());
            }
        }
        const auto count = query.empty() ? names.size() : model->matches_.size();
        model->count_    = count;
        model->click_    = {};
        arrange();
        desktop.file_count_->SetText(
            std::to_string(count) + " " + Text(count == 1 ? "fileItem" : "fileItems"));
        none->SetAttribute("height", count ? "0" : "55");
        none->SetVisible(count == 0);
        if (count) {
            desktop.file_selection_ = names[model->Index(model->selected_)];
        }
        pane->SetAvailable(count != 0);
        if (desktop.details_ && count) {
            InspectFile(desktop, *model->slot_, model->Index(model->selected_));
        } else if (!model->slot_->GetChildren().empty()) {
            (void)model->slot_->RemoveChild(*model->slot_->GetChildren().front());
        }
    };
    filter(desktop.file_query_);
    if (!desktop.version_) {
        desktop.update_files_ = [&desktop, model, filter, save, grid = desktop.grid_] {
            auto  owner     = model->list_.lock();
            auto& data      = desktop.disk_->directory_;
            auto* workspace = data.Find(desktop.selected_);
            if (!owner || !workspace || desktop.grid_ != grid || data.Loading() ||
                data.Result() != Status::SUCCESS || data.Names().empty() ||
                workspace->HasChanges(desktop.file_changed_) != Status::SUCCESS) {
                return false;
            }
            const auto offset = owner->GetScrollOffset();
            save->SetEnabled(desktop.file_changed_);
            desktop.pending_preview_.reset();
            filter(desktop.search_ ? desktop.search_->GetText() : desktop.file_query_);
            owner->ScrollTo(offset);
            return true;
        };
    }
    if (desktop.search_) {
        desktop.BindSearch(filter);
        FileKeys(desktop, model, filter);
    }
}

}  // namespace XOS::PocketFolder
