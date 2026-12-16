/**
 * @file settings.cc
 * @brief Builds a tabbed preference pane for the desktop, active workspace and disk.
 */

#include "controls.h"
#include "../main/pages.h"
#include "../shared/motion.h"
#include "../shared/browser.h"

namespace XOS::PocketFolder {

namespace {
/**
 * @brief Draw the current application preferences.
 * @param desktop Session owner.
 * @param list Settings container.
 */
void General(Desktop& desktop, Group& list) {
    using Platform::LoginState;
#ifdef __APPLE__
    constexpr auto unavailable    = "loginUnavailable";
    constexpr auto backgroundNote = "keepOpenNote";
#else
    constexpr auto unavailable    = "loginDesktopUnavailable";
    constexpr auto backgroundNote = "trayKeepNote";
#endif
    auto       startup = Category(list, "startupSection");
    const auto status  = Platform::LoginStatus();
    const auto detail  = status == LoginState::UNAVAILABLE ? unavailable
                         : status == LoginState::APPROVAL  ? "loginApproval"
                                                           : "loginNote";
    auto       login   = Setting(*startup, "Power", 0xff188e8f, "login", Text(detail));
    if (status == LoginState::APPROVAL) {
        Act(
            *login,
            Text("loginReview"),
            [&desktop] {
                Platform::ReviewLogin();
                desktop.Refresh();
            },
            kControl,
            "ArrowUpRight")
            ->SetAttribute("id", "login-review");
    } else {
        auto action = SettingSwitch(desktop, *login, "login", status == LoginState::ENABLED);
        if (status == LoginState::UNAVAILABLE) {
            action->SetEnabled(false);
            action->SetOpacity(.47f);
        } else {
            action->SetOnCheckedChanged([&desktop](bool enabled) {
                const bool accepted = Platform::SetLoginEnabled(enabled);
                desktop.Refresh(accepted ? std::string{} : Text("loginError"));
            });
        }
    }
    auto background = Setting(*startup, "PanelRight", 0xff427fe1, "keepOpen", Text(backgroundNote));
    Toggle(desktop, *background, "keepOpen", "keepOpen", false);
    auto actions = Category(list, "operationSection");
    auto confirm =
        Setting(*actions, "HardDrive", 0xff7060ca, "confirmUnload", Text("confirmUnloadNote"));
    Toggle(desktop, *confirm, "confirmUnload", "confirmUnmount", true);
    auto appearance   = Category(list, "interface");
    auto languages    = Setting(*appearance, "Language", 0xff387ad5, "language", Text("langNote"));
    const auto policy = desktop.preferences_.LanguagePolicy();
    Choices(
        desktop,
        *languages,
        "language",
        {Text("system"), Text("chinese"), Text("english")},
        policy == "en"   ? 2
        : policy == "zh" ? 1
                         : 0,
        [&desktop](auto selected) {
            if (!selected || *selected > 2) {
                return;
            }
            const std::string tag      = *selected == 0 ? "system" : *selected == 1 ? "zh" : "en";
            const auto        previous = Language();
            const auto        changed  = SetLanguage(tag == "system" ? Platform::Language() : tag);
            if (!changed || !desktop.preferences_.Put("language", tag)) {
                (void)SetLanguage(previous);
                desktop.Refresh(Text("writeError"));
                return;
            }
            desktop.Refresh();
        });
    auto motion = Setting(*appearance, "Sparkles", 0xff7765db, "motion", Text("motionHint"));
    Toggle(desktop, *motion, "motion", "motion", true);
}

/**
 * @brief Show active edition, application build and plugin count.
 * @param desktop Session owner.
 * @param list Settings container.
 */
void About(Desktop& desktop, Group& list) {
    auto brand = Box(list, 7);
    Style(
        *brand,
        {
            {     "align-items", "center"},
            {"padding-vertical",     "22"}
    });
    Brand(*brand, 94);
    Line(*brand, Text("app"), 20);
    Line(*brand, "PocketFolder · " + Text("appRelease"), 13, kQuiet);
    auto group   = Section(list);
    auto release = Setting(*group, "Info", 0xff317adf, "appVersion", "PocketFolder 0.1.0");
    Act(
        *release, Text("helpAbout"), [&desktop] { StorageGuide(desktop); }, kControl, "CircleHelp")
        ->SetAttribute("id", "about-guide");
    auto plugins = Setting(*group, "LayoutGrid", 0xff287983, "modules", "XCOM");
    Line(*plugins, std::to_string(desktop.plugins_.Count()));
    auto plans = Setting(*group, "Sparkles", 0xff7765db, "plans", "Free · Plus · Pro");
    Act(
        *plans,
        desktop.license_.Name(),
        [&desktop] { desktop.Go(Page::PLANS); },
        kControl,
        "ArrowUpRight")
        ->SetAttribute("id", "about-plans");
}
}

/**
 * @brief Present appearance and storage options.
 * @param desktop Current desktop.
 * @param body Interior pane.
 */
void Settings(Desktop& desktop, Group& body) {
    Style(
        body,
        {
            {"padding-horizontal", "24"},
            {  "padding-vertical", "11"},
            {    "padding-bottom",  "0"},
            {               "gap",  "0"}
    });
    auto heading = Heading(body, Text("settings"));
    heading->SetAttribute("margin-bottom", "0");
    if (desktop.settings_tab_ == SettingsTab::WORKSPACE && !desktop.names_.empty()) {
        SpacePicker(desktop, *heading, "workspace-choices");
    }
    auto tabs = Box(body, Language() == "en" ? 15 : 30, true);
    tabs->SetAttribute("height", "43");
    auto tab = [&](SettingsTab value, const char* key, const char* icon) {
        const bool active = desktop.settings_tab_ == value;
        auto       slot   = Box(*tabs);
        slot->SetAttribute("height", "43");
        auto action = Act(
            *slot,
            Text(key),
            [&desktop, value] {
                if (desktop.settings_tab_ != value) {
                    desktop.settings_tab_ = value;
                    desktop.Refresh();
                }
            },
            kCanvas,
            icon);
        Style(
            *action,
            {
                {                "id",  key},
                {            "height", "40"},
                {         "icon-size", "16"},
                {"padding-horizontal",  "2"}
        });
        action->SetTextColor(active ? kLink : 0xffadb6c5);
        if (active) {
            auto border = Box(*slot);
            border->SetAttribute("height", "2");
            border->SetBackground(0xff659fff);
        }
    };
    tab(SettingsTab::GENERAL, "generalTab", "SlidersHorizontal");
    tab(SettingsTab::WORKSPACE, "workspaceTab", "FolderCog");
    tab(SettingsTab::STORAGE, "storageTab", "Database");
    tab(SettingsTab::ABOUT, "aboutTab", "Info");
    Rule(body);
    auto list = Scroll(body, 0);
    list->GetParent()->SetAttribute("margin-right", "-16");
    list->SetAttribute("padding-right", "16");
    list->SetAttribute("padding-bottom", "12");
    Reveal(*list, desktop.Motion() && desktop.last_page_ == Page::SETTINGS);
    switch (desktop.settings_tab_) {
    case SettingsTab::GENERAL:   General(desktop, *list); break;
    case SettingsTab::WORKSPACE: WorkspaceSettings(desktop, *list); break;
    case SettingsTab::STORAGE:   StorageSettings(desktop, *list); break;
    case SettingsTab::ABOUT:     About(desktop, *list); break;
    }
}

}  // namespace XOS::PocketFolder
