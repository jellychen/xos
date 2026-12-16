/**
 * @file shell.cc
 * @brief Assembles the dark desktop frame, sidebar and context-sensitive content.
 */

#include "pages.h"
#include "../shared/workspace-art.h"
#include "sliding-pane.h"
#include <components/ui/platform/pointer-event.h>
#include "../workspaces/workspace-dialog.h"
#include "../dialog/modal.h"
#include <components/ui/view/interaction/menu-window.h>
#include <components/ui/view/interaction/menu-style.h>
#include <components/ui/view/interaction/menu-item.h>
#include "../shared/motion.h"
#include <algorithm>
#include "../shared/hairline.h"
#include "../../biz/settings/files.h"

namespace XOS::PocketFolder {

/**
 * @brief Allow switching or opening disks even when the sidebar is hidden.
 * @param desktop Current desktop.
 * @param bar Host row.
 * @param inspection Render a disk picker that stays on the inspection page.
 */
void DiskSelector(Desktop& desktop, Group& bar, bool inspection) {
    auto selector = Box(bar, 6, true);
    selector->SetAttribute("height", "28");
    selector->SetAttribute("corner-radius", "6");
    if (inspection) {
        selector->SetAttribute("height", "32");
        selector->SetAttribute("padding-horizontal", "11");
        selector->SetBackground(kControl);
        selector->SetPhysicalBorder(1, 0xff393939);
    }
    Art(*selector, "icons/HardDrive.svg", 15);
    const auto title = desktop.disk_ ? DisplayPath(desktop.disk_->Path().stem()) : Text("app");
    auto       file  = Line(*selector, title, 13, inspection ? kInk : kQuiet);
    file->SetAttribute("max-width", "165");
    Art(*selector, "icons/ChevronDown.svg", 12);
    auto button = RowAction(*selector, title, {});
    button->SetAttribute("id", inspection ? "doctor-disk" : "disk-selector");
    button->SetOnClick([&desktop, inspection, weak = std::weak_ptr(button)] {
        auto anchor = weak.lock();
        if (!anchor) {
            return;
        }
        std::vector<UI::MenuItem> menu;
        for (const auto& disk : desktop.disks_) {
            UI::MenuItem item;
            item.text_      = DisplayPath(disk->Path().filename());
            item.checked_   = desktop.disk_ == disk.get();
            item.on_select_ = [&desktop, inspection, path = disk->Path()] {
                for (const auto& target : desktop.disks_) {
                    if (target->Path() == path) {
                        desktop.Select(target.get());
                        if (inspection) {
                            desktop.Go(Page::DOCTOR);
                        }
                        return;
                    }
                }
            };
            menu.push_back(std::move(item));
        }
        if (desktop.disk_) {
            UI::MenuItem reveal;
            reveal.text_      = Text("showLocal");
            reveal.svg_icon_  = ReadSetting(Platform::Assets() / "icons/FolderOpen.svg");
            reveal.on_select_ = [&desktop,
                                 path = DisplayPath(desktop.disk_->Path().parent_path())] {
                if (!desktop.show_folder_(path)) {
                    desktop.Refresh(Text("error"));
                }
            };
            menu.push_back(std::move(reveal));
        }
        for (bool create : {false, true}) {
            UI::MenuItem item;
            item.text_     = Text(create ? "newDisk" : "openDisk");
            item.svg_icon_ = ReadSetting(
                Platform::Assets() / "icons" / (create ? "Plus.svg" : "FolderOpen.svg"));
            item.on_select_ = [&desktop, create] { DiskDialog(desktop, create); };
            menu.push_back(std::move(item));
        }
        auto style     = UI::MenuStyle::FromAppearance({.dark_ = true});
        style.animate_ = desktop.Motion();
        (void)UI::MenuWindow::Open(*anchor, std::move(menu), {}, style);
    });
}

/**
 * @brief Open the same quick guide from the sidebar and the About page.
 * @param desktop Current desktop.
 */
void StorageGuide(Desktop& desktop) {
    auto form  = Form(Text("helpAbout"));
    auto topic = [&](const char* icon, const char* title, const char* note) {
        auto row = Box(*form, 12, true);
        Art(*row, std::string("icons/") + icon + ".svg", 20);
        auto words = Box(*row, 3);
        Grow(*words);
        Line(*words, Text(title), 14);
        Paragraph(*words, Text(note));
    };
    topic("FolderOpen", "quickOpen", "quickHelp");
    Rule(*form);
    topic("History", "history", "guideHistory");
    Rule(*form);
    topic("HardDrive", "showLocal", "guideDisk");
    (void)Present(desktop, form, Text("helpAbout"), Text("done"), [] { return std::string{}; });
}

namespace {
/**
 * @brief Build one navigation item with optional selected treatment.
 * @param desktop Current desktop.
 * @param parent Sidebar panel.
 * @param page Destination page.
 * @param key Localized caption key.
 * @param icon Name of the vector glyph.
 */
void Nav(Desktop& desktop, Group& parent, Page page, const char* key, const char* icon) {
    const auto active =
        desktop.page_ == page || (page == Page::SPACES && desktop.page_ == Page::FILES);
    const auto points = page == Page::MOUNTS && desktop.disk_ ? desktop.disk_->MountCount() : 0;
    if (page == Page::PLANS || points || (active && desktop.client_frame_)) {
        auto item = Box(parent, 10, true);
        Style(
            *item,
            {
                {            "height", "31"},
                {     "corner-radius",  "7"},
                {"padding-horizontal", "11"}
        });
        if (desktop.client_frame_) {
            item->SetAttribute("corner-radius", "5");
            if (active) {
                auto mark = Box(*item);
                Style(
                    *mark,
                    {
                        {     "position", "absolute"},
                        {         "left",        "0"},
                        {          "top",      "6.5"},
                        {       "height",       "18"},
                        {        "width",        "3"},
                        {"corner-radius",      "1.5"}
                });
                mark->SetBackground(0xff68abff);
            }
        }
        if (active) {
            item->SetBackground(kSelected);
        }
        Art(*item, std::string("icons/") + icon + ".svg", 15);
        Grow(*Line(
            *item,
            Text(page == Page::PLANS ? "planShort" : key),
            13,
            active ? SK_ColorWHITE : kInk));
        if (points || page == Page::PLANS) {
            auto badge = Box(*item, 0, true);
            Style(
                *badge,
                {
                    {"padding-horizontal",  "6"},
                    {            "height", "20"},
                    {     "corner-radius",  "6"}
            });
            badge->SetBackground(active ? 0xff414141 : 0xff292929);
            Line(*badge, points ? std::to_string(points) : desktop.license_.Name(), 12);
        }
        RowAction(*item, Text(key), [&desktop, page] { desktop.Go(page); }, active);
        return;
    }
    auto button = Act(
        parent,
        Text(key),
        [&desktop, page] { desktop.Go(page); },
        active ? kSelected : kSidebar,
        icon);
    Style(
        *button,
        {
            {        "text-align", "left"},
            {            "height",   "31"},
            {          "icon-gap",   "10"},
            {"padding-horizontal",   "11"},
            {         "font-size",   "13"}
    });
}

/**
 * @brief Keep navigation in the macOS sidebar when expanded and in the toolbar elsewhere.
 * @param desktop Current desktop.
 * @param row Host toolbar.
 * @param background Surface shared with the containing panel.
 */
void TravelButtons(Desktop& desktop, Group& row, SkColor background) {
    for (bool forward : {false, true}) {
        auto arrow = Act(
            row,
            "",
            [&desktop, forward] { desktop.Travel(forward); },
            background,
            forward ? "ChevronRight" : "ChevronLeft");
        Style(
            *arrow,
            {
                {              "width",                             "27"},
                {             "height",                             "28"},
                {            "padding",                              "3"},
                {"accessibility-label", Text(forward ? "next" : "prior")}
        });
        const bool enabled = !(forward ? desktop.next_ : desktop.previous_).empty();
        arrow->SetEnabled(enabled);
        if (!enabled) {
            arrow->SetOpacity(.43f);
        }
    }
}

/**
 * @brief Display real local disk utilization, omitting the meter on hosts without this information.
 * @param desktop Current desktop.
 * @param side Sidebar.
 */
void Capacity(Desktop& desktop, Group& side) {
    if (!desktop.disk_) {
        return;
    }
    std::error_code error;
    const auto      usage = std::filesystem::space(desktop.disk_->Path().parent_path(), error);
    if (error || usage.capacity == 0 || usage.free > usage.capacity) {
        return;
    }
    const auto used  = usage.capacity - usage.free;
    auto       panel = Box(side, 10);
    Style(
        *panel,
        {
            {"padding-horizontal", "12"},
            {  "padding-vertical",  "8"},
            {     "margin-bottom", "18"},
            {     "corner-radius",  "7"}
    });
    panel->SetBackground(kSidebar);
    auto label = Box(*panel, 8, true);
    Art(*label, "icons/Database.svg", 15);
    Grow(*Line(*label, Text("localStorage"), 13));
    Art(*label, "icons/ChevronRight.svg", 13);
    auto meter = Box(*panel);
    Style(
        *meter,
        {
            {       "height",   "5"},
            {"corner-radius", "2.5"}
    });
    meter->SetBackground(0xff383838);
    auto fill = Box(*meter);
    Style(
        *fill,
        {
            {        "width", std::to_string(100.0 * used / usage.capacity) + "%"},
            {       "height",                                                 "5"},
            {"corner-radius",                                               "2.5"}
    });
    fill->SetBackground(0xff659fff);
    auto       amount = Size(used);
    const auto total  = Size(usage.capacity);
    const auto unit   = amount.find(' ');
    if (unit != std::string::npos && total.ends_with(amount.substr(unit))) {
        amount.resize(unit);
    }
    Line(*panel, Text("usedSpace") + " " + amount + " / " + total, 12, kQuiet);
    RowAction(*panel, Text("localStorage"), [&desktop] {
        desktop.settings_tab_ = SettingsTab::STORAGE;
        desktop.Go(Page::SETTINGS);
    });
}

/**
 * @brief Match the hint and focus border to the search field without replacing its input session.
 * @param desktop Current desktop.
 * @param search Field frame.
 */
void SearchHint(Desktop& desktop, Group& search) {
    const auto shortcut = desktop.client_frame_ ? "Ctrl F" : "⌘ F";
    auto       suffix   = Box(search);
    Style(
        *suffix,
        {
            {          "width", desktop.client_frame_ ? "32" : "23"},
            {         "height",                                "26"},
            {    "align-items",                            "center"},
            {"justify-content",                            "center"}
    });
    desktop.clear_search_ = Act(*suffix, "", {}, kSidebar, "X");
    Style(
        *desktop.clear_search_,
        {
            {"accessibility-label", Text("clearSearch")},
            {            "padding",                 "0"},
            {              "width",                "24"},
            {             "height",                "26"},
            {          "icon-size",                "14"},
            {           "position",          "absolute"}
    });
    desktop.clear_search_->SetVisible(!desktop.search_->GetText().empty());
    auto hint = Line(*suffix, shortcut, 11, kQuiet);
    hint->SetVisible(desktop.search_->GetText().empty());
    desktop.search_->AddEventListener("focus", [hint](UI::ViewEvent& event) {
        if (auto* frame = event.GetTarget().GetParent()) {
            frame->SetPhysicalBorder(1, 0xff75aaff);
        }
        hint->SetVisible(false);
    });
    desktop.search_->AddEventListener("blur", [hint](UI::ViewEvent& event) {
        if (auto* frame = event.GetTarget().GetParent()) {
            frame->SetPhysicalBorder(1, kRule);
        }
        hint->SetVisible(static_cast<UI::TextField&>(event.GetTarget()).GetText().empty());
    });
}

/**
 * @brief Build disk branding, storage selector and persistent navigation.
 * @param desktop Current desktop.
 * @param parent Horizontal content row.
 */
void Sidebar(Desktop& desktop, Group& parent) {
    auto side = Box(parent, 2);
    side->SetAttribute("position", "absolute");
    side->SetAttribute("top", "0");
    side->SetAttribute("right", "0");
    Style(
        *side,
        {
            {             "width",  "204"},
            {            "height", "100%"},
            {"padding-horizontal",   "10"},
            {    "padding-bottom",   "13"}
    });
    side->SetBackground(kSidebar);
    auto edge = std::make_shared<Hairline>(kRule, true);
    Style(
        *edge,
        {
            {"position", "absolute"},
            {   "right",        "0"},
            {     "top",        "0"},
            {  "bottom",        "0"}
    });
    side->AddChild(edge);
    if (!desktop.client_frame_) {
        Box(*side)->SetAttribute("height", "46");
    }
    auto brand = Box(*side, 8, true);
    Style(
        *brand,
        {
            {       "height", "46"},
            { "padding-left",  "5"},
            {"margin-bottom", "12"}
    });
    Brand(*brand, 38);
    auto words = Box(*brand, 1);
    Line(*words, Text("app"), 15);
    Line(*words, Language() == "zh" ? "PocketFolder" : Text("tag"), 12, kQuiet);
    if (desktop.client_frame_) {
        brand->SetAttribute("margin-top", "15");
        brand->SetAttribute("margin-bottom", "17");
    }
    /*
     * Keep the disk selector above its actions. History has a dedicated workspace
     * switcher and retains the disk menu in the title bar.
     */
    const bool history = desktop.page_ == Page::HISTORY && !desktop.names_.empty();
    if (!history) {
        auto heading = Box(*side, 6, true);
        Style(
            *heading,
            {
                {  "margin-top",  "4"},
                {"padding-left", "11"}
        });
        Line(*heading, Text("disks"), 12, kQuiet);
        auto help =
            Act(*heading, "", [&desktop] { StorageGuide(desktop); }, kSidebar, "CircleHelp");
        Style(
            *help,
            {
                {                 "id",   "storage-guide"},
                {              "width",              "24"},
                {             "height",              "24"},
                {            "padding",               "4"},
                {        "margin-left",              "-5"},
                {          "icon-size",              "13"},
                {"accessibility-label", Text("helpAbout")}
        });
        Grow(*Box(*heading));
        auto add = Act(*heading, "", [&desktop] { DiskDialog(desktop, true); }, kSidebar, "Plus");
        Style(
            *add,
            {
                {              "width",            "32"},
                {            "padding",             "4"},
                {"accessibility-label", Text("newDisk")}
        });
        /*
         * Only the disk rows scroll. A short catalog uses its actual height, while
         * the fixed action for opening another disk remains reachable below it.
         */
        auto       disks    = Scroll(*side, 2);
        const auto visible  = std::min<std::size_t>(desktop.disks_.size(), 4);
        auto*      viewport = disks->GetParent();
        Style(
            *viewport,
            {
                { "flex-grow",                                            "0"},
                {"flex-basis",                                         "auto"},
                {    "height", std::to_string(visible ? visible * 33 - 2 : 0)}
        });
        viewport->SetVisible(visible != 0);
        disks->SetAttribute("padding-right", "0");
        for (const auto& disk : desktop.disks_) {
            const bool current = disk.get() == desktop.disk_;
            auto       diskRow = Box(*disks, 0, true);
            Style(
                *diskRow,
                {
                    {       "height", "31"},
                    {"corner-radius",  "7"}
            });
            if (current) {
                diskRow->SetBackground(0xff272727);
            }
            Art(*diskRow, "icons/HardDrive.svg", 15)->SetAttribute("margin-left", "11");
            auto name = Line(*diskRow, DisplayPath(disk->Path().stem()), 13);
            Grow(*name);
            Style(
                *name,
                {
                    { "margin-left", "10"},
                    {"margin-right",  "8"}
            });
            if (current) {
                Art(*diskRow, "icons/ActiveCheck.svg", 15)->SetAttribute("margin-right", "10");
            }
            RowAction(
                *diskRow,
                DisplayPath(disk->Path().stem()),
                [&desktop, target = disk.get()] { desktop.Select(target); },
                current);
        }
        auto open = Act(
            *side,
            Text("openDisk"),
            [&desktop] { DiskDialog(desktop, false); },
            kSidebar,
            "FolderOpen");
        open->SetTextColor(kQuiet);
        open->SetAttribute("id", "sidebar-open-disk");
        Style(
            *open,
            {
                {        "text-align", "left"},
                {"padding-horizontal",   "11"},
                {          "icon-gap",   "10"},
                {            "height",   "31"}
        });
        Box(*side)->SetAttribute("height", "7");
        Rule(*side);
        Box(*side)->SetAttribute("height", "8");
    }
    Nav(desktop, *side, Page::SPACES, "spaces", "LayoutGrid");
    Nav(desktop, *side, Page::HISTORY, "history", "History");
    if (history) {
        Box(*side)->SetAttribute("height", "14");
        Rule(*side);
        auto heading = Box(*side, 6, true);
        heading->SetAttribute("margin-top", "16");
        heading->SetAttribute("padding-right", "4");
        Style(
            *heading,
            {
                {"padding-left", "12"},
                {      "height", "32"}
        });
        Grow(*Line(*heading, Text("mySpaces"), 12, kQuiet));
        auto add =
            Act(*heading, "", [&desktop] { EditWorkspace(desktop, false); }, kSidebar, "Plus");
        Style(
            *add,
            {
                {              "width",        "30"},
                {            "padding",         "4"},
                {"accessibility-label", Text("add")}
        });
        auto spaces = Scroll(*side, 2);
        spaces->SetAttribute("padding-right", "0");
        for (std::size_t i = 0; i < desktop.names_.size(); ++i) {
            const auto& name   = desktop.names_[i];
            const bool  active = name == desktop.selected_;
            auto        entry  = Box(*spaces, 9, true);
            Style(
                *entry,
                {
                    {            "height", "33"},
                    {"padding-horizontal", "11"},
                    {     "corner-radius",  "7"}
            });
            if (active) {
                entry->SetBackground(0xff292929);
            }
            WorkspaceArt(*entry, desktop.disk_->Color(name), 19);
            Grow(*Line(*entry, name, 13, active ? SK_ColorWHITE : kInk));
            if (active) {
                Art(*entry, "icons/ActiveCheck.svg", 15);
            }
            RowAction(
                *entry,
                name,
                [&desktop, name] {
                    if (desktop.selected_ == name) {
                        return;
                    }
                    desktop.selected_ = name;
                    desktop.history_query_.clear();
                    desktop.revision_ = 0;
                    desktop.version_  = 0;
                    desktop.folder_   = "/";
                    desktop.file_query_.clear();
                    desktop.Refresh();
                },
                active)
                ->SetAttribute("id", "history-space-" + std::to_string(i));
        }
    } else {
        if (desktop.disk_ && desktop.disk_->Online()) {
            auto       access = Box(*side, 0, true);
            const bool ready  = desktop.disk_->MountCount() != 0;
            auto       open   = Act(
                *access,
                Text(ready ? "openDesktop" : "showDesktop"),
                [&desktop] { OpenFolder(desktop, {}); },
                kSidebar,
                "FolderOpen");
            Grow(*open);
            Style(
                *open,
                {
                    {                "id", "desktop-access"},
                    {        "text-align",           "left"},
                    {            "height",             "31"},
                    {"padding-horizontal",             "11"},
                    {          "icon-gap",             "10"}
            });
            if (ready) {
                auto eject =
                    Act(*access, "", [&desktop] { DisconnectDisk(desktop); }, kSidebar, "Power");
                Style(
                    *eject,
                    {
                        {              "width",                 "30"},
                        {             "height",                 "29"},
                        {            "padding",                  "4"},
                        {"accessibility-label",      Text("unmount")},
                        {                 "id", "desktop-disconnect"}
                });
            }
        }
        Nav(desktop, *side, Page::DOCTOR, "doctor", "ShieldCheck");
        Grow(*Box(*side));
        Capacity(desktop, *side);
    }
    Nav(desktop, *side, Page::PLANS, "plans", "Sparkles");
    Box(*side)->SetAttribute("height", "2");
    Rule(*side);
    Box(*side)->SetAttribute("height", "2");
    auto bottom      = Box(*side, 6, true);
    auto preferences = Box(*bottom);
    Grow(*preferences);
    Nav(desktop, *preferences, Page::SETTINGS, "settings", "Settings");
    auto guide = Act(*bottom, "", [&desktop] { StorageGuide(desktop); }, kSidebar, "CircleHelp");
    Style(
        *guide,
        {
            {                 "id",    "folder-guide"},
            {"accessibility-label", Text("helpAbout")},
            {              "width",              "30"},
            {             "height",              "30"},
            {          "icon-size",              "16"},
            {       "margin-right",               "4"},
            {            "padding",               "4"}
    });
}

/**
 * @brief Show the appropriate first open or empty disk action.
 * @param desktop Current desktop.
 * @param body Available content.
 */
void Welcome(Desktop& desktop, Group& body) {
    auto center = Box(body, 15);
    Grow(*center);
    Style(
        *center,
        {
            {    "align-items", "center"},
            {"justify-content", "center"}
    });
    if (desktop.disk_) {
        Art(*center, "images/detail.svg", 138);
    } else {
        Brand(*center, 116);
    }
    Line(*center, Text(desktop.disk_ ? "first" : "welcome"), 25);
    Line(*center, Text(desktop.disk_ ? "firstHint" : "intro"), 15, kQuiet);
    auto actions = Box(*center, 10, true);
    actions->SetAttribute("margin-top", "12");
    if (!desktop.disk_) {
        Act(
            *actions,
            Text("openDisk"),
            [&desktop] { DiskDialog(desktop, false); },
            kControl,
            "FolderOpen");
        Act(*actions, Text("newDisk"), [&desktop] { DiskDialog(desktop, true); }, kAccent, "Plus");
    } else {
        Workspaces(desktop, *actions);
    }
    Reveal(*center, desktop.Motion());
}
}

/**
 * @brief Build a consistent page title and action row.
 * @param body Interior pane.
 * @param title Localized title.
 * @return Action container.
 */
Panel Heading(Group& body, const std::string& title) {
    auto heading = Box(body, 10, true);
    Style(
        *heading,
        {
            {       "height", "40"},
            {"margin-bottom",  "7"}
    });
    auto caption = Line(*heading, title, 20);
    caption->SetAttribute("font-weight", "500");
    Grow(*caption);
    return heading;
}

/**
 * @brief Build the navigation, disk selector and page chrome.
 * @param desktop Current desktop.
 * @param root Vertical frame root.
 */
void Shell(Desktop& desktop, Group& root) {
    if (!desktop.disk_ && desktop.page_ != Page::SETTINGS && desktop.page_ != Page::PLANS) {
        FirstFolder(desktop, root);
        return;
    }
    auto row = Box(root, 0, true);
    Grow(*row);
    auto navigation = std::make_shared<UI::SlidingPane>(204, desktop.sidebar_);
    navigation->SetAttribute("id", "sidebar-pane");
    row->AddChild(navigation);
    desktop.sidebar_pane_ = navigation;
    Sidebar(desktop, *navigation);
    auto content = Box(*row);
    Grow(*content);
    content->SetAttribute("height", "100%");
    auto bar = Box(*content, 9, true);
    Style(
        *bar,
        {
            {       "height", "45"},
            { "padding-left", "20"},
            {"padding-right", "20"}
    });
    /*
     * Native moves start only after descendants decline the press. Include padding,
     * inter-control gaps and both sides of the traffic lights in the caption.
     */
    bar->SetWindowDrag(true);
    if (!desktop.client_frame_) {
        const int inset = desktop.page_ == Page::HISTORY ? 20 : 16;
        navigation->SetOnExtentChanged([bar = std::weak_ptr(bar), inset](float extent) {
            if (auto toolbar = bar.lock()) {
                toolbar->EditLayout([leading = inset + 204 - extent](YGNodeRef node) {
                    YGNodeStyleSetPadding(node, YGEdgeLeft, leading);
                });
            }
        });

        /*
         * Keep the button under the pointer even during a rapid reversal. This overlay
         * sits above both the moving sidebar surface and the expanding center column.
         */
        auto frame = Box(*row, 0, true);
        Style(
            *frame,
            {
                {     "position", "absolute"},
                {         "left",        "0"},
                {          "top",        "0"},
                {        "width",      "204"},
                {       "height",       "46"},
                { "padding-left",       "82"},
                {"padding-right",       "15"}
        });
        frame->SetWindowDrag(true);
        auto fold = Act(*frame, "", [&desktop] { desktop.ToggleSidebar(); }, kSidebar, "PanelLeft");
        Style(
            *fold,
            {
                {                 "id",  "caption-fold"},
                {              "width",            "27"},
                {             "height",            "28"},
                {            "padding",             "4"},
                {"accessibility-label", Text("sidebar")}
        });
        Grow(*Box(*frame));
        TravelButtons(desktop, *frame, kSidebar);
    } else {
        bar->SetAttribute("padding-left", "22");
        auto expand = Act(*bar, "", [&desktop] { desktop.ToggleSidebar(); }, kCanvas, "PanelLeft");
        expand->SetAttribute("id", "caption-fold");
        Style(
            *expand,
            {
                {              "width",            "26"},
                {            "padding",             "3"},
                {"accessibility-label", Text("sidebar")}
        });
        TravelButtons(desktop, *bar, kCanvas);
        auto separator = std::make_shared<Hairline>(kRule, true);
        Style(
            *separator,
            {
                {           "height", "18"},
                {"margin-horizontal",  "4"}
        });
        bar->AddChild(separator);
    }
    DiskSelector(desktop, *bar);
    Art(*bar, "icons/ChevronRight.svg", 13);
    constexpr const char* views[] = {
        "spaces", "history", "mounts", "doctor", "settings", "plans", "files"};
    auto route = Line(
        *bar,
        (desktop.page_ == Page::FILES || desktop.page_ == Page::HISTORY)
            ? desktop.selected_
            : Text(views[static_cast<unsigned>(desktop.page_)]),
        13);
    if (desktop.page_ == Page::HISTORY) {
        route->SetAttribute("margin-left", "11");
        route->SetAttribute("font-weight", "500");
    }
    Grow(*route);
    const bool files   = desktop.page_ == Page::FILES;
    const bool mounts  = desktop.page_ == Page::MOUNTS;
    const bool history = desktop.page_ == Page::HISTORY;
    if ((desktop.page_ == Page::SPACES || files || history) && desktop.disk_ &&
        desktop.disk_->Online() && !desktop.names_.empty()) {
        auto search = Box(*bar, 7, true);
        search->SetAttribute("id", "toolbar-search");
        Style(
            *search,
            {
                {            "height",                               "32"},
                {             "width", Language() == "en" ? "218" : "180"},
                {"padding-horizontal",                                "9"},
                {     "corner-radius",                                "8"}
        });
        if (desktop.client_frame_) {
            search->SetAttribute("corner-radius", "5");
        }
        search->SetBackground(0xff151515);
        search->SetPhysicalBorder(1, kRule);
        Style(
            *search,
            {
                {"hover-border-color",        "#595959"},
                {  "hover-background",        "#242424"},
                {        "transition", "110ms ease-out"}
        });
        Art(*search, "icons/Search.svg", 15);
        desktop.search_ = Input(
            *search,
            Text(
                files     ? "searchFiles"
                : history ? "searchVersions"
                          : "search"),
            files     ? desktop.file_query_
            : history ? desktop.history_query_
                      : desktop.query_);
        desktop.search_->SetBackground(SK_ColorTRANSPARENT);
        desktop.search_->SetPhysicalBorder(0, SK_ColorTRANSPARENT);
        Grow(*desktop.search_);
        Style(
            *desktop.search_,
            {
                {   "outline-width",         "0"},
                {"hover-background", "#00000000"},
                {"focus-background", "#00000000"},
                {         "padding",         "2"},
                {       "font-size",        "13"},
                {          "height",        "29"}
        });
        /*
         * Pressing the magnifier, shortcut hint or field padding must focus search.
         * Text selection and the clear button consume their own input first.
         */
        search->SetPointerHandler(
            [field = std::weak_ptr(desktop.search_)](const UI::PointerEvent& event) {
                if (event.type_ != UI::PointerEvent::Type::DOWN) {
                    return false;
                }
                if (auto input = field.lock()) {
                    (void)input->RequestFocus();
                }
                return true;
            });
        SearchHint(desktop, *search);
        if (history) {
            auto help = Act(*bar, "", [&desktop] { HistoryHelp(desktop); }, kCanvas, "CircleHelp");
            Style(
                *help,
                {
                    {              "width",                 "30"},
                    {            "padding",                  "4"},
                    {"accessibility-label", Text("historyGuide")}
            });
        } else {
            auto toggle = Act(
                *bar,
                "",
                [&desktop] { desktop.ToggleDetails(); },
                desktop.details_ ? kControl : kCanvas,
                "PanelRight");
            desktop.details_button_ = toggle;
            toggle->SetAttribute("id", "caption-details");
            Style(
                *toggle,
                {
                    {"accessibility-label",                 Text("showDetails")},
                    {              "width", desktop.client_frame_ ? "26" : "30"},
                    {             "height",                                "30"},
                    {      "corner-radius",   desktop.client_frame_ ? "5" : "7"},
                    { "padding-horizontal",                                 "5"}
            });
        }
    } else if (
        desktop.disk_ &&
        (desktop.page_ == Page::DOCTOR || desktop.page_ == Page::PLANS ||
         desktop.page_ == Page::SETTINGS) &&
        desktop.disk_->Online()) {
        Act(*bar, Text("back"), [&desktop] { desktop.Go(Page::SPACES); }, kCanvas, "ArrowLeft");
    } else if (desktop.disk_) {
        auto status = Box(*bar, 6, true);
        auto led    = Box(*status);
        led->SetSize(SkSize::Make(6, 6));
        led->SetCornerRadius(3);
        led->SetBackground(desktop.disk_->Online() ? kGreen : kQuiet);
        Line(*status, Text(desktop.disk_->Online() ? "online" : "offline"), 12, kQuiet);
    }
    Rule(*content);
    auto body = Box(*content, 8);
    Grow(*body);
    Style(
        *body,
        {
            {"padding-horizontal", "20"},
            {  "padding-vertical", "13"}
    });
    if (desktop.page_ == Page::PLANS) {
        Plans(desktop, *body);
    } else if (desktop.page_ == Page::SETTINGS) {
        Settings(desktop, *body);
    } else if (!desktop.disk_) {
        Welcome(desktop, *body);
    } else if (desktop.page_ == Page::DOCTOR || !desktop.disk_->Online()) {
        Doctor(desktop, *body);
    } else if (desktop.page_ == Page::MOUNTS) {
        Mounts(desktop, *body);
    } else if (desktop.names_.empty()) {
        Welcome(desktop, *body);
    } else if (desktop.page_ == Page::HISTORY) {
        History(desktop, *body);
    } else if (desktop.page_ == Page::FILES) {
        Files(desktop, *body);
    } else {
        Workspaces(desktop, *body);
    }
    if (desktop.message_.empty() &&
        (desktop.page_ == Page::DOCTOR || desktop.page_ == Page::PLANS ||
         desktop.page_ == Page::SETTINGS || !desktop.disk_ || !desktop.disk_->Online())) {
        return;
    }
    Rule(*content);
    auto status = Box(*content, 12, true);
    Style(
        *status,
        {
            {            "height", "31"},
            {"padding-horizontal", "22"}
    });
    if (desktop.workspace_count_ && desktop.message_.empty()) {
        status->AddChild(desktop.workspace_count_);
        Grow(*desktop.workspace_count_);
        if (desktop.disk_->MountCount()) {
            Art(*status, "icons/CircleCheckGreen.svg", 14);
            Line(*status, Text("desktopReady"), 12, kQuiet);
        }
        return;
    }
    if (files && desktop.file_count_ && desktop.message_.empty()) {
        status->AddChild(desktop.file_count_);
        Grow(*desktop.file_count_);
        if (desktop.disk_->directory_.Transferred()) {
            Line(*status, Text("transferDone"), 12, kQuiet);
        } else if (desktop.version_ || desktop.file_changed_) {
            Line(*status, Text(desktop.version_ ? "fileReadOnly" : "fileChanges"), 12, kQuiet);
        }
        return;
    }
    if (history && desktop.history_count_ && desktop.message_.empty()) {
        status->AddChild(desktop.history_count_);
        Grow(*desktop.history_count_);
        auto limit = Act(
            *status,
            Text("retentionLimit") + "  " + std::to_string(desktop.history_limit_),
            [&desktop] {
                desktop.settings_tab_ = SettingsTab::WORKSPACE;
                desktop.Go(Page::SETTINGS);
            },
            kCanvas,
            "ChevronRight");
        limit->SetTextColor(kQuiet);
        Style(
            *limit,
            {
                {    "font-size",       "12"},
                {    "icon-size",       "13"},
                {"icon-position", "trailing"},
                {       "height",       "26"}
        });
        return;
    }
    const bool connected = desktop.disk_ && desktop.disk_->MountCount();
    const auto summary =
        mounts ? Text(connected ? "desktopReady" : "desktopOff")
        : desktop.page_ == Page::FILES && desktop.disk_ && desktop.disk_->directory_.Transferred()
            ? Text("transferDone")
            : std::to_string(desktop.names_.size()) + " " + Text("workspaceCount") +
                  (connected ? "   ·   " + Text("desktopReady") : std::string{});
    Grow(*Line(
        *status,
        desktop.message_.empty() ? summary : desktop.message_,
        12,
        desktop.message_.empty() ? kQuiet : kLink));
    if (mounts) {
#ifdef __APPLE__
        Line(*status, "macOS", 12, kQuiet);
#elif defined(_WIN32)
        Line(*status, "Windows", 12, kQuiet);
#else
        Line(*status, "Linux", 12, kQuiet);
#endif
    }
}

}  // namespace XOS::PocketFolder
