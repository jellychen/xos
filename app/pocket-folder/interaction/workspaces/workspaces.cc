/**
 * @file workspaces.cc
 * @brief Manages workspace selection, metadata and permanent operations.
 */

#include "../main/pages.h"
#include "../shared/workspace-art.h"
#include "../main/sliding-pane.h"
#include "workspace-row.h"
#include "folder-light.h"
#include "workspace-dialog.h"
#include "order.h"
#include "../shared/motion.h"
#include "../shared/browser.h"
#include <components/ui/view/container/scroll-view.h>
#include "../shared/hairline.h"
#include <components/ui/view/interaction/menu-window.h>
#include <components/ui/view/interaction/menu-style.h>
#include <components/ui/view/interaction/menu-item.h>
#include <algorithm>
#include <limits>
#include "../../biz/settings/files.h"
#include <components/ui/view/controller/basic/svg.h>
#include "../dialog/modal.h"

namespace XOS::PocketFolder {

namespace {

/**
 * @brief Enter the live root without attaching a desktop folder or launching another app.
 * @param desktop Session owning the currently visible catalog.
 * @param name Workspace selected by a pointer, keyboard or menu action.
 */
void BrowseWorkspace(Desktop& desktop, const std::string& name) {
    if (desktop.page_ != Page::SPACES || !desktop.disk_) {
        return;
    }

    /*
     * A previous listing can finish between navigating back and clicking another row.
     * Never associate its pending data with the newly selected workspace.
     */
    auto& directory = desktop.disk_->directory_;
    if (directory.Loading() && !directory.Poll()) {
        desktop.Refresh(Explain(Status::BUSY));
        return;
    }
    desktop.selected_ = name;
    desktop.revision_ = 0;
    Browse(desktop, 0, "/");
}

/**
 * @brief Share row actions between secondary clicks and the trailing menu.
 * @param desktop Current session.
 * @param name Name captured when opening the menu.
 * @param anchor Menu owner.
 * @param position Optional pointer location inside the row.
 */
void WorkspaceMenu(
    Desktop&               desktop,
    const std::string&     name,
    UI::Element&           anchor,
    std::optional<SkPoint> position = {}) {
    auto action = [&desktop, &name](
                      const char* key, const char* icon, std::function<void()> command) {
        UI::MenuItem item;
        item.text_      = std::string_view(key) == "quickOpen" ? FolderCommand() : Text(key);
        item.svg_icon_  = ReadSetting(Platform::Assets() / "icons" / (std::string(icon) + ".svg"));
        item.on_select_ = [&desktop, name, command = std::move(command)] {
            desktop.selected_ = name;
            desktop.Refresh();
            command();
        };
        return item;
    };
    std::vector<UI::MenuItem> menu;
    menu.push_back(action("browse", "FolderOpen", [&desktop] { Browse(desktop, 0, "/"); }));
    menu.push_back(action(
        "quickOpen", "ArrowUpRight", [&desktop] { OpenFolder(desktop, desktop.selected_); }));
    menu.push_back(action("saveWithNote", "Pencil", [&desktop] { VersionDialog(desktop); }));
    menu.push_back(action("history", "History", [&desktop] { desktop.Go(Page::HISTORY); }));

    menu.push_back(action("rename", "Pencil", [&desktop] { EditWorkspace(desktop, true); }));
    menu.push_back(action("remove", "Trash2", [&desktop] { DeleteWorkspace(desktop); }));
    const bool editable = !desktop.disk_->Connection();
    menu[4].enabled_    = editable;
    menu[5].enabled_    = editable;
    Status      result{};
    const auto* summary = desktop.disk_->Describe(name, result);
    menu[2].enabled_    = summary && summary->changed_;
    auto style          = UI::MenuStyle::FromAppearance({.dark_ = true});
    style.animate_      = desktop.Motion();
    (void)UI::MenuWindow::Open(anchor, std::move(menu), position, style);
}

/**
 * @brief Display live details only for the chosen workspace.
 * @param desktop Current desktop.
 * @param body Two-pane layout.
 * @param changed Whether the user actually selected a different workspace.
 */
void Details(Desktop& desktop, Group& body, bool changed) {
    auto panel = Box(body, 8);
    Style(
        *panel,
        {
            {         "width",  "280"},
            {        "height", "100%"},
            {  "padding-left",   "19"},
            { "padding-right",   "18"},
            {   "padding-top",    "6"},
            {"padding-bottom",   "15"}
    });
    panel->SetBackground(kCanvas);
    auto glow = std::make_shared<FolderLight>();
    Style(
        *glow,
        {
            {"position", "absolute"},
            {    "left",        "0"},
            {     "top",        "0"},
            {   "width",      "280"},
            {  "height",      "220"}
    });
    panel->AddChild(glow);
    auto light = Art(*panel, "images/aurora.svg", 280);
    Style(
        *light,
        {
            {"position", "absolute"},
            {    "left",        "0"},
            {     "top",        "0"},
            {  "height",      "220"}
    });
    auto detailHeading = Box(*panel, 4, true);
    detailHeading->SetAttribute("height", "25");
    Grow(*Line(*detailHeading, Text("details"), 13, 0xffb3bdcd));
    auto hide = Act(*detailHeading, "", [&desktop] { desktop.ToggleDetails(); }, kSidebar, "X");
    Style(
        *hide,
        {
            {            "padding",                 "3"},
            {              "width",                "29"},
            {             "height",                "26"},
            {"accessibility-label", Text("showDetails")}
    });
    auto art = Box(*panel, 4);
    art->SetAttribute("align-items", "center");
    auto folder = WorkspaceArt(*art, desktop.disk_->Color(desktop.selected_), 105);
    folder->SetSize(SkSize::Make(105, 90));
    auto name = Line(*art, desktop.selected_, 17);
    Style(
        *name,
        {
            {"max-width", "100%"}
    });
    Status result{};
    auto*  summary = desktop.disk_->Describe(desktop.selected_, result);
    const std::vector<Strata::Snapshot> empty;
    const auto&                         versions = summary ? summary->recent_ : empty;
    Line(
        *art,
        summary ? Size(summary->bytes_) + "   ·   " + std::to_string(summary->count_) + " " +
                      Text(summary->count_ == 1 ? "versionUnit" : "versionUnits")
                : Explain(result),
        12.5f,
        0xffafbac9);
    // Offer the same action before and after the native driver is ready.
    auto*      mount = desktop.disk_->Connection();
    const bool ready = !mount || mount->State() == Strata::Platform::MountState::MOUNTED;
    auto       open  = Act(
        *panel,
        ready ? FolderCommand() : Text("changing"),
        [&desktop] { OpenFolder(desktop, desktop.selected_); },
        0xff273750,
        "ArrowUpRight");
    open->SetPhysicalBorder(1, 0xff385478);
    open->SetTextColor(0xffc7e1ff);
    open->SetAttribute("hover-background", "#32496a");
    open->SetEnabled(ready);
    Style(
        *open,
        {
            {        "id", "folder-open"},
            {"margin-top",           "5"}
    });
    auto actions = Box(*panel, 8, true);
    auto browse  = Act(
        *actions, Text("browse"), [&desktop] { Browse(desktop, 0, "/"); }, kControl, "FolderOpen");
    browse->SetAttribute("id", "folder-browse");
    Grow(*browse);
    auto save = Act(
        *actions,
        Text("save"),
        [&desktop] { VersionDialog(desktop); },
        summary && summary->changed_ ? kAccent : kControl,
        "CirclePlus");
    save->SetAttribute("id", "folder-save");
    save->SetEnabled(summary && summary->changed_);
    save->SetOpacity(summary && summary->changed_ ? 1.f : .52f);
    if (Language() == "en") {
        browse->SetAttribute("padding-horizontal", "5");
        save->SetAttribute("padding-horizontal", "5");
        save->SetAttribute("width", "118");
    } else {
        Grow(*save);
    }
    Box(*panel)->SetAttribute("height", "1");
    Rule(*panel);
    auto row = Box(*panel, 8, true);
    row->SetAttribute("height", "25");
    auto heading = Line(*row, Text("recent"), 13);
    heading->SetAttribute("font-weight", "400");
    Grow(*heading);
    auto all =
        Act(*row, Text("all"), [&desktop] { desktop.Go(Page::HISTORY); }, kCanvas, "ChevronRight");
    all->SetTextColor(kLink);
    Style(
        *all,
        {
            {     "icon-position", "trailing"},
            {"padding-horizontal",        "0"},
            {         "icon-size",       "13"},
            {          "icon-gap",        "3"},
            {         "font-size",       "12"}
    });
    auto recent = Scroll(*panel, 0);
    recent->SetAttribute("padding-right", "8");
    recent->SetAttribute("id", "recent-content");
    if (summary) {
        Strata::Snapshot current;
        current.label_   = Text("liveTree");
        current.message_ = Text(summary->changed_ ? "hasEdits" : "noEdits");
        if (summary->baseline_ > 0) {
            current.message_ += " · " + Text("basedOn") + " v" + std::to_string(summary->baseline_);
        }
        auto live = RevisionRow(*recent, current, 0, versions.size() + 1);
        RowAction(*live, current.label_ + " " + current.message_, [&desktop] {
            Browse(desktop, 0, "/");
        })->SetAttribute("id", "recent-live");
    }
    if (versions.empty()) {
        Line(*recent, Text(summary ? "beforeFirst" : "stateUnknown"), 12, kQuiet);
    }
    for (std::size_t i = 0; i < versions.size(); ++i) {
        const auto& item  = versions[i];
        auto        event = RevisionRow(
            *recent, item, i + 1, versions.size() + 1, item.version_ == summary->baseline_);
        RowAction(
            *event,
            Text("revision") + " v" + std::to_string(item.version_),
            [&desktop, id = item.version_] {
                desktop.revision_ = id;
                desktop.Go(Page::HISTORY);
            })
            ->SetAttribute("id", "recent-" + std::to_string(i));
    }
    Rule(*panel);
    auto edits = Box(*panel, 7, true);
    edits->SetAttribute("margin-top", "7");
    auto rename = Act(
        *edits, Text("rename"), [&desktop] { EditWorkspace(desktop, true); }, kControl, "Pencil");
    auto remove =
        Act(*edits, Text("remove"), [&desktop] { DeleteWorkspace(desktop); }, 0xff292020, "Trash2");
    rename->SetAttribute("id", "workspace-rename");
    remove->SetAttribute("id", "workspace-delete");
    Grow(*rename);
    Grow(*remove);
    remove->SetTextColor(kRisk);
    remove->SetPhysicalBorder(1, 0xff493031);
    rename->SetEnabled(!mount);
    remove->SetEnabled(!mount);
    if (changed && desktop.Motion()) {
        LiftFolder(*folder);
        Enter(*recent, 0, 0, .92f);
    }
}
}

/**
 * @brief Build workspace selection and details.
 * @param desktop Current desktop.
 * @param body Interior pane.
 */
void Workspaces(Desktop& desktop, Group& body) {
    auto       add           = [&desktop] { EditWorkspace(desktop, false); };
    const auto saveAllButton = [&desktop](Group& parent) {
        auto save = Act(
            parent,
            Text("saveAll"),
            [&desktop] { VersionDialog(desktop, true); },
            kControl,
            "LayersBlue");
        save->SetAttribute("id", "workspace-save-all");
        save->SetAttribute("height", "32");
        save->SetEnabled(false);
        save->SetOpacity(.48f);
        return save;
    };
    if (desktop.names_.empty()) {
        auto tools = Box(body, 8, true);
        saveAllButton(*tools);
        Act(*tools, Text("add"), add, kAccent, "Plus")->SetAttribute("id", "workspace-new");
        return;
    }
    Style(
        body,
        {
            {           "padding", "0"},
            {"padding-horizontal", "0"},
            {  "padding-vertical", "0"}
    });
    auto row = Box(body, 0, true);
    Grow(*row);
    auto main = Box(*row, 0);
    Grow(*main);
    Style(
        *main,
        {
            {            "height", "100%"},
            {"padding-horizontal",   "20"}
    });
    auto title = Box(*main, 6, true);
    Style(
        *title,
        {
            {            "height", "66"},
            {"padding-horizontal",  "0"}
    });
    auto heading = Line(*title, Text("spaces"), 20);
    heading->SetAttribute("font-weight", "500");
    heading->SetAttribute("flex-shrink", "1");
    auto chip = Box(*title);
    Style(
        *chip,
        {
            {            "height",     "24"},
            {         "min-width",     "25"},
            {"padding-horizontal",      "8"},
            {   "justify-content", "center"},
            {     "corner-radius",      "6"}
    });
    chip->SetBackground(kControl);
    auto count = Line(*chip, std::to_string(desktop.names_.size()), 13, 0xffb5b5b5);
    count->SetAttribute("text-align", "center");
    Grow(*Box(*title));
    BrowserModes(desktop, *title);
    auto saveAll = saveAllButton(*title);
    auto create  = Act(*title, Text("workspaceNewAction"), add, kAccent, "Plus");
    create->SetAttribute("accessibility-label", Text("add"));
    create->SetAttribute("id", "workspace-new");
    Style(
        *create,
        {
            {            "height", "32"},
            {"padding-horizontal", "11"}
    });
    auto  search = desktop.search_;
    Panel header;
    if (!desktop.grid_) {
        header        = Box(*main);
        auto headings = Box(*header, 0, true);
        Style(
            *headings,
            {
                {"padding-horizontal",  "9"},
                {            "height", "35"}
        });
        OrderControls(desktop, *headings);
        Rule(*header);
        Box(*header)->SetAttribute("height", "4");
    }
    auto list = Scroll(*main);
    list->SetAttribute("padding-right", "0");
    if (desktop.Motion() && (!desktop.rendered_ || desktop.last_page_ != Page::SPACES)) {
        Enter(*list, 0, 0, .94f);
    }
    if (desktop.grid_) {
        Style(
            *list,
            {
                {    "flex-direction",  "row"},
                {         "flex-wrap", "wrap"},
                {               "gap",    "8"},
                {"padding-horizontal",    "1"},
                {       "padding-top",    "5"},
                {    "padding-bottom",   "20"}
        });
    }
    using Rows           = std::vector<std::pair<std::string, std::weak_ptr<WorkspaceRow>>>;
    auto       rows      = std::make_shared<Rows>();
    auto       inspector = AddInspector(desktop, *row);
    const auto pane      = desktop.inspector_pane_.lock();
    pane->SetOnPresentationChanged([&desktop, inspector](bool shown) {
        if (shown && inspector->GetChildren().empty()) {
            Details(desktop, *inspector, false);
        }
    });
    auto choose = [&desktop, rows, inspector](const std::string& name) {
        const bool changed = desktop.selected_ != name;
        if (changed) {
            for (const auto& [id, ref] : *rows) {
                if (id != name && id != desktop.selected_) {
                    continue;
                }
                if (auto item = ref.lock()) {
                    item->Select(id == name);
                }
            }
            desktop.selected_ = name;
            desktop.revision_ = 0;
            desktop.Remember();
        }
        if (changed && !inspector->GetChildren().empty()) {
            (void)inspector->RemoveChild(*inspector->GetChildren().front());
        }
        if (desktop.details_ && inspector->GetChildren().empty()) {
            Details(desktop, *inspector, changed);
        }
    };
    bool dirty = false;
    for (const auto& [index, summary] : OrderedItems(desktop)) {
        dirty                = dirty || (summary && summary->changed_);
        const auto& name     = desktop.names_[index];
        const bool  selected = name == desktop.selected_;
        auto        line     = std::make_shared<WorkspaceRow>(summary);
        line->SetAttribute("id", "workspace-row-" + std::to_string(index));
        list->AddChild(line);
        rows->emplace_back(name, line);
        Style(
            *line,
            {
                {     "min-width",                              "0"},
                {   "flex-shrink",                              "0"},
                {"flex-direction", desktop.grid_ ? "column" : "row"},
                {   "align-items",                         "center"}
        });
        auto context = [&desktop, name](UI::ViewEvent& event) {
            event.PreventDefault();
            const auto& point = std::get<UI::PointerEvent>(event.GetValue());
            WorkspaceMenu(
                desktop, name, event.GetCurrentTarget(), SkPoint::Make(point.x_, point.y_));
        };
        line->AddEventListener("context-menu", UI::EventPhase::CAPTURE, context);
        if (desktop.grid_) {
            Style(
                *line,
                {
                    {         "height",        "150"},
                    {          "width",        "150"},
                    {    "padding-top",         "27"},
                    {    "align-items",     "center"},
                    {"justify-content", "flex-start"},
                    {  "corner-radius",         "12"}
            });
        } else {
            Style(
                *line,
                {
                    {            "height", "49"},
                    {   "margin-vertical",  "2"},
                    {"padding-horizontal",  "9"},
                    {     "corner-radius",  "8"}
            });
        }
        if (desktop.client_frame_ && !desktop.grid_) {
            line->SetAttribute("corner-radius", "5");
            line->AddMarker();
        }
        auto menu = [&desktop, &name, index](Group& container) {
            auto more = Act(container, "", {}, kCanvas, "Ellipsis");
            more->SetAttribute("id", "workspace-more-" + std::to_string(index));
            more->SetAttribute("button-color", "transparent");
            more->SetAttribute("hover-background", "#484848");
            Style(
                *more,
                {
                    {              "width",         "27"},
                    {            "padding",          "3"},
                    {          "icon-size",         "17"},
                    {"accessibility-label", Text("more")}
            });
            more->SetOnClick([&desktop, name, anchor = std::weak_ptr(more)] {
                if (auto element = anchor.lock()) {
                    WorkspaceMenu(desktop, name, *element);
                }
            });
            return more;
        };
        auto select = [&desktop, name, choose, weak = std::weak_ptr(line)] {
            if (auto row = weak.lock()) {
                if (row->DoubleClick()) {
                    BrowseWorkspace(desktop, name);
                } else {
                    choose(name);
                }
            }
        };
        auto group = Box(*line, desktop.grid_ ? 5 : 10, !desktop.grid_);
        if (!desktop.grid_) {
            SizeWorkspaceCell(*group, WorkspaceOrder::NAME);
        } else {
            group->SetAttribute("align-items", "center");
            group->SetAttribute("width", "100%");
        }
        auto folder = WorkspaceArt(*group, desktop.disk_->Color(name), desktop.grid_ ? 68 : 38);
        if (desktop.grid_) {
            folder->SetSize(SkSize::Make(68, 58));
        } else {
            folder->SetSize(SkSize::Make(38, 33));
        }
        auto texts = Box(*group, desktop.grid_ ? 4 : 1);
        if (!desktop.grid_) {
            Grow(*texts);
        } else {
            Style(
                *texts,
                {
                    {       "align-items", "center"},
                    {             "width",   "100%"},
                    {"padding-horizontal",      "9"}
            });
        }
        auto caption = Line(*texts, name, 13);
        Style(
            *caption,
            {
                {         "font-size",       desktop.grid_ ? "14" : "13"},
                {       "font-weight",     desktop.grid_ ? "500" : "400"},
                {        "text-align", desktop.grid_ ? "center" : "left"},
                {     "text-overflow",                        "ellipsis"},
                {            "height",                              "20"},
                {        "min-height",                              "20"},
                {"padding-horizontal",                               "0"},
                {  "padding-vertical",                               "0"}
        });
        caption->SetTextColor(selected ? SK_ColorWHITE : 0xffe3e3e3);
        auto state = Box(*line, 6, true);
        if (desktop.grid_) {
            Style(
                *state,
                {
                    {"position", "absolute"},
                    {    "left",       "13"},
                    {     "top",        "7"},
                    {  "height",       "18"},
                    {   "right",       "34"}
            });
        } else {
            SizeWorkspaceCell(*state, WorkspaceOrder::CHANGES);
        }
        state->SetAttribute("id", "edit-state-" + std::to_string(index));
        state->SetAttribute(
            "accessibility-label",
            Text(
                !summary            ? "editUnknown"
                : summary->changed_ ? "hasEdits"
                                    : "noEdits"));
        if (!summary) {
            Line(*state, Text("editUnknown"), 12, kRisk);
        } else if (summary->changed_) {
            Art(*state, "icons/CheckGreen.svg", 16);
        }
        if (desktop.grid_) {
            auto meta = Line(
                *texts,
                summary ? Size(summary->bytes_) + " · " + std::to_string(summary->count_) + " " +
                              Text(summary->count_ == 1 ? "versionUnit" : "versionUnits")
                        : "—",
                12,
                kQuiet);
            Style(
                *meta,
                {
                    {"text-align",                                  "center"},
                    {        "id", "workspace-meta-" + std::to_string(index)}
            });
            RowAction(*line, name, select, selected)->SetAttribute("id", "workspace-action");
            auto more = menu(*line);
            Style(
                *more,
                {
                    {"position", "absolute"},
                    {     "top",        "3"},
                    {   "right",        "4"},
                    {  "height",       "26"}
            });
            line->Bind(caption, more, {}, selected);
            continue;
        }
        constexpr auto color = 0xffb5b5b5;
        SizeWorkspaceCell(
            *Line(*line, summary ? Size(summary->bytes_) : "—", 13, color), WorkspaceOrder::SIZE);
        SizeWorkspaceCell(
            *Line(*line, summary ? std::to_string(summary->count_) : "—", 13, color),
            WorkspaceOrder::VERSIONS);
        auto last = Box(*line, 0, true);
        SizeWorkspaceCell(*last, WorkspaceOrder::SAVED);
        Grow(*Line(
            *last,
            !summary || summary->recent_.empty() ? "—" : ShortDate(summary->recent_.front().time_),
            13,
            color));
        auto more      = menu(*last);
        auto separator = std::make_shared<Hairline>(0xff292929);
        // Keep the device-pixel rule outside both adjacent hover and selection fills.
        separator->SetAttribute("margin-horizontal", "13");
        list->AddChild(separator);
        RowAction(*line, name, select, selected, 40)->SetAttribute("id", "workspace-action");
        line->Bind(caption, more, separator, selected);
    }
    saveAll->SetEnabled(dirty);
    saveAll->SetOpacity(dirty ? 1.f : .48f);
    auto none = Box(*main, 12);
    Grow(*none);
    Style(
        *none,
        {
            {             "id", "workspace-empty"},
            {    "align-items",          "center"},
            {"justify-content",          "center"},
            { "padding-bottom",              "62"}
    });
    Art(*none, "icons/Search.svg", 28);
    Line(*none, Text("none"), 17);
    auto reset = Act(*none, Text("clearSearch"), {}, kControl, "X");
    reset->SetAttribute("id", "workspace-reset");
    desktop.workspace_count_ = std::make_shared<UI::Label>();
    desktop.workspace_count_->SetFontSize(12);
    desktop.workspace_count_->SetTextColor(kQuiet);
    desktop.workspace_count_->SetAttribute("id", "workspace-count");
    auto filter = [&desktop, rows, empty = std::weak_ptr(none), count, choose, pane, header, list](
                      const std::string& query) {
        desktop.query_ = query;
        if (desktop.clear_search_) {
            desktop.clear_search_->SetVisible(!query.empty());
        }
        const std::string* first    = nullptr;
        std::size_t        visible  = 0;
        bool               selected = false;
        std::size_t        modified = 0, unknown = 0;
        for (const auto& [name, ref] : *rows) {
            auto item = ref.lock();
            if (!item) {
                continue;
            }
            auto       lower = [](char ch) { return ch >= 'A' && ch <= 'Z' ? ch + 32 : int(ch); };
            const bool found =
                query.empty() ||
                std::search(
                    name.begin(), name.end(), query.begin(), query.end(), [lower](char a, char b) {
                        return lower(a) == lower(b);
                    }) != name.end();
            item->SetMatch(found);
            if (found) {
                ++visible;
                modified += item->Changed();
                unknown += !item->Known();
                if (!first) {
                    first = &name;
                }
                selected |= desktop.selected_ == name;
            }
        }
        desktop.workspace_visible_ = visible != 0;
        if (auto message = empty.lock()) {
            message->SetVisible(!visible);
        }
        if (header) {
            header->SetVisible(visible != 0);
        }
        if (auto* viewport = list->GetParent()) {
            viewport->SetVisible(visible != 0);
            if (auto* scroll = dynamic_cast<UI::ScrollView*>(viewport)) {
                scroll->ScrollTo(0);
            }
        }
        auto totals = std::to_string(visible) + " " +
                      Text(visible == 1 ? "singleWorkspace" : "workspaceCount");
        if (visible) {
            totals += "  ·  " + std::to_string(modified) + " " + Text("modifiedCount");
        }
        if (unknown) {
            totals += "  ·  " + std::to_string(unknown) + " " + Text("stateUnknown");
        }
        desktop.workspace_count_->SetText(totals);
        count->SetText(std::to_string(visible));
        pane->SetAvailable(visible != 0);
        if (first) {
            choose(selected ? desktop.selected_ : *first);
        }
    };
    filter(desktop.query_);
    if (!search) {
        return;
    }
    desktop.BindSearch(filter, reset);
    auto key = [&desktop, rows, choose, filter](UI::ViewEvent& event) {
        if (!desktop.search_ || desktop.search_->HasMarkedText() ||
            desktop.Owner() != desktop.window_) {
            return;
        }
        const auto command  = std::get<UI::TextCommand>(event.GetValue());
        const bool inSearch = &event.GetTarget() == desktop.search_.get();
        const bool onRow    = event.GetTarget().GetId() == "workspace-action";
        const bool onRoot   = &event.GetCurrentTarget() == &event.GetTarget();
        if (command == UI::TextCommand::ESCAPE && !desktop.query_.empty()) {
            event.PreventDefault();
            (void)desktop.search_->SetText("");
            filter("");
            return;
        }
        if (!inSearch && !onRow && !onRoot) {
            return;
        }
        const bool across = desktop.grid_ && !inSearch &&
                            (command == UI::TextCommand::LEFT || command == UI::TextCommand::RIGHT);
        if (!across && command != UI::TextCommand::UP && command != UI::TextCommand::DOWN &&
            command != UI::TextCommand::ENTER) {
            return;
        }
        event.PreventDefault();
        auto it = std::find_if(rows->begin(), rows->end(), [&](const auto& entry) {
            return entry.first == desktop.selected_;
        });
        if (it == rows->end()) {
            return;
        }
        if (command == UI::TextCommand::ENTER) {
            if (auto current = it->second.lock(); current && current->IsVisible()) {
                BrowseWorkspace(desktop, desktop.selected_);
            }
            return;
        }
        auto current = it->second.lock();
        if (!current || !current->IsVisible()) {
            return;
        }
        int        distance = across || inSearch ? 1 : current->Columns();
        const auto step =
            command == UI::TextCommand::DOWN || command == UI::TextCommand::RIGHT ? 1 : -1;
        for (auto i = it - rows->begin() + step;
             i >= 0 && i < static_cast<std::ptrdiff_t>(rows->size());
             i += step) {
            const auto& [name, ref] = (*rows)[i];
            auto item               = ref.lock();
            if (!item || !item->IsVisible()) {
                continue;
            }
            if (--distance > 0) {
                continue;
            }
            choose(name);
            if (auto* scroller = dynamic_cast<UI::ScrollView*>(item->GetParent()->GetParent())) {
                const auto bounds = item->GetBounds();
                const auto offset = scroller->GetScrollOffset();
                const auto height = scroller->GetBounds().height();
                if (bounds.top() < offset) {
                    scroller->ScrollTo(bounds.top());
                } else if (bounds.bottom() > offset + height) {
                    scroller->ScrollTo(bounds.bottom() - height);
                }
            }
            break;
        }
    };
    auto* root = &body;
    while (root->GetParent()) {
        root = static_cast<Group*>(root->GetParent());
    }
    /*
     * Capture already runs at the target. Register once so a key with no focused
     * descendant advances exactly one row or opens exactly one directory.
     */
    root->AddEventListener("key-command", UI::EventPhase::CAPTURE, key);
}

}  // namespace XOS::PocketFolder
