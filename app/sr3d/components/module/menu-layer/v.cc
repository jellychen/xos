/**
 * @file v.cc
 * @brief Anchor one modal menu above the rest of the workspace.
 */

#include "v.h"
#include "../base/toolbar-menu.h"
#include "../mode-menu/v.h"
#include "../language-menu/v.h"
#include "../theme-menu/v.h"
#include "../application-menu/v.h"
#include "../document-menu/v.h"
#include "../add-menu/v.h"
#include "../edit-header/v.h"
#include "../import-menu/v.h"
#include "../placement-menu/v.h"
#include "../light-menu/v.h"
#include "../material-menu/v.h"
#include "../light-picker/v.h"
#include "../scene-filter-menu/v.h"
#include "../layout/v.h"
#include "../button/v.h"
#include "components/ui/backend/key-event.h"
#include "components/ui/view/base/element-host.h"
#include "components/ui/view/controller/basic/button.h"
#include <algorithm>
#include <vector>

namespace XOS::Sr3d::Detail {
namespace {

/** @brief Walk only the mounted menu, in display order, skipping disabled branches. */
void CollectActions(
    const UI::ElementGroup&                   group,
    std::vector<std::shared_ptr<UI::Button>>& items) {
    for (const auto& child : group.GetChildren()) {
        if (!child->IsVisible() || !child->IsEnabled()) {
            continue;
        }
        if (const auto button = std::dynamic_pointer_cast<UI::Button>(child)) {
            items.push_back(button);
        } else if (const auto* inner = dynamic_cast<const UI::ElementGroup*>(child.get())) {
            CollectActions(*inner, items);
        }
    }
}

}

void NavigateMenu(UI::ElementHost& host, const UI::KeyEvent& key) {
    const auto symbol = key.symbol_;
    const bool tab    = symbol == 9 || symbol == 0xff09;
    const bool up     = symbol == 0xff52 || symbol == 0xf700 || (tab && key.shift_);
    const bool down   = symbol == 0xff54 || symbol == 0xf701 || (tab && !key.shift_);
    const bool home   = symbol == 0xff50 || symbol == 0xf729;
    const bool end    = symbol == 0xff57 || symbol == 0xf72b;
    const bool enter  = symbol == 13 || symbol == 0xff0d || symbol == 0xff8d || symbol == ' ';
    if (!(up || down || home || end || enter) || key.control_ || key.alt_ || key.super_) {
        return;
    }
    const auto panel = host.Find<UI::ElementGroup>("menu");
    if (!panel) {
        return;
    }
    std::vector<std::shared_ptr<UI::Button>> items;
    CollectActions(*panel, items);
    if (items.empty()) {
        return;
    }
    auto current = std::ranges::find(items, host.GetFocusedElement());
    if (current == items.end()) {
        current = std::ranges::find_if(
            items, [](const auto& item) { return item->GetId() == "menu-current"; });
    }
    const auto  count = items.size();
    std::size_t index = current - items.begin();
    if (home || (current == items.end() && !up && !end)) {
        index = 0;
    } else if (end || current == items.end()) {
        index = count - 1;
    } else if (!enter) {
        index = up ? (index + count - 1) % count : (index + 1) % count;
    }
    // Reuse native activation, so Enter and a pointer release publish the same command.
    if (items[index]->RequestFocus() && enter && items[index] == host.GetFocusedElement()) {
        host.OnTextInput({.command_ = UI::TextCommand::ACTIVATE});
    }
}

/**
 * @brief Anchor one modal menu above the rest of the workspace.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @param width Available width in logical points.
 * @param height Available height in logical points.
 * @param anchorLeft Measured leading edge of the toolbar menu trigger.
 * @return A detached declaration owned by the caller.
 */
Node MenuLayer(
    const State&    state,
    const Dispatch& send,
    float           width,
    float           height,
    float           anchorLeft,
    float           anchorTop) {
    /*
     * Anchor each menu at its owning edge. Yoga measures the widest translated
     * row, including the check column. The dismissal layer has no visual states.
     */
    auto panel = Build::Column()
                     .Id("menu")
                     .Attr("position", "absolute")
                     .Attr("top", kTitleHeight - 6)
                     .Padding(6)
                     .Background(Tone("#262628", "#ffffff"))
                     .Radius(12)
                     .Attr(
                         "box-shadow",
                         Tone("0 9px 24px -5px #80000000, 0 1px 3px #59000000, "
                              "inset 0 0 0 1px #2effffff, inset 0 1px 0 #27ffffff",
                              "0 9px 24px -5px #39223145, 0 1px 3px #20223145, "
                              "inset 0 0 0 0.5px #35182436, inset 0 1px 0 #ffffff"));
    switch (state.menu_) {
    case Menu::MODE: panel.Attr("left", 12).Children(ModeMenu(state, send)); break;
    case Menu::APP:
        panel.Attr("left", state.caption_inset_ + 14)
            .Attr("top", kTabHeight - 1)
            .Children(ApplicationMenu(state, send));
        break;
    case Menu::THEME:
    case Menu::LANGUAGE:
        panel.Attr("right", TabActionRight(state.client_chrome_, state.menu_ == Menu::THEME ? 2 : 1))
            .Attr("top", kTabHeight - 1)
            .Children(state.menu_ == Menu::THEME ? ThemeMenu(send) : LanguageMenu(state, send));
        break;
    case Menu::DOCUMENT:
        panel.Attr("right", width < kCompactToolbarWidth ? 78 : 130)
            .Children(DocumentMenu(state, send));
        break;
    case kEditMoreMenu.menu_:
        panel.Attr("left", std::clamp(anchorLeft, 8.f, std::max(8.f, width - 310.f)))
            .Children(EditMoreMenu(state, send, height - kTitleHeight - 24));
        break;
    case kImportMenu.menu_: panel.Attr("left", anchorLeft).Children(ImportMenu(send)); break;
    case kPrimitiveMenu.menu_:
        panel.Attr("left", anchorLeft).Children(AddMenu(state, send).Id("primitive-menu"));
        break;
    case kPlacementMenu.menu_:
        panel.Attr("left", anchorLeft).Children(PlacementMenu(state, send));
        break;
    case kLightMenu.menu_:
        panel.Attr("left", anchorLeft).Children(LightMenu(state, send).Id("light-menu"));
        break;
    case Menu::FINISH_MAP:
    case Menu::FINISH_LIST: {
        const float extent = state.menu_ == Menu::FINISH_MAP ? 190.f : 236.f;
        const float top =
            anchorTop + extent + 31.f <= height ? anchorTop + 31.f : anchorTop - extent;
        panel.Attr("right", 20).Attr("top", std::max(8.f, top)).Children(MaterialMenu(state, send));
        break;
    }
    case Menu::FINISH_TINT:
    case Menu::LAMP_TINT:
    case Menu::AMBIENT_TINT:
        panel.Attr("left", std::clamp(anchorLeft - 286.f, 8.f, std::max(8.f, width - 284.f)))
            .Attr("top", std::clamp(anchorTop - 14.f, 8.f, std::max(8.f, height - 388.f)))
            .Children(LightPicker(state, send));
        break;
    case Menu::FILTER:
        panel.Attr("right", 16)
            .Attr("top", kTitleHeight + kSectionHeight)
            .Children(SceneFilterMenu(state, send));
        break;
    default: return Build::Column();
    }
    return At(0, 0, width, height)
        .Id("popup")
        .Children(
            Build::Button("")
                .Attr("button-color", "transparent")
                .Attr("raised", false)
                .Attr("focusable", false)
                .Width(width)
                .Height(height)
                .Attr("position", "absolute")
                .OnClick(Bind(send, Command::DISMISS))
                .Attr("accessibility-label", Translate("@close")),
            std::move(panel));
}

}
