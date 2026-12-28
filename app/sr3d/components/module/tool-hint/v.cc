/**
 * @file v.cc
 * @brief Reuse the tool's localized accessible name, including disabled controls.
 */
#include "v.h"
#include "../label/v.h"
#include "../tool-rail/m.h"
#include "components/ui/view/base/element-host.h"
#include "components/ui/view/controller/basic/button.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Append only shortcuts routed by the host for this command.
 * @param id Stable button identifier.
 * @return Key chord for the current platform, or an empty string.
 */
Key Shortcut(Key id, bool editing = false) {
    if (id == "tip-@cadCommands") return "F";
    if (id == "tip-@cadPush") return "E";
    if (id == "tip-rail-@cadCenterCircle") return "Shift+C";
    if (id == "tip-rail-@cadLine") return "Shift+A";
    if (id == "tip-rail-@cadTrim") return "T";
    if (id == "tip-rail-@measure") return "Ctrl+=";
    if (id == "cad-dock-@position") return "G";
    if (id == "cad-dock-@rotation") return "R";
    if (id == "cad-dock-@scale") return "S";
    if (id == "cad-dock-@cadCopy") return "Shift+D";
    if (id == "cad-dock-@boolean") return "Q";
    if (id == "cad-find") return "F";
    if (id == "cad-more") return "Shift+F";
    if (id == "tip-rail-@cadBridge") return "Shift+B";
    if (id == "rig-move") return "G";
    if (id == "rig-rotate") return "R   ·   R R";
    if (id == "rig-scale") return "S   ·   S Y Y";
    if (id == "rig-focus") return "/";
    if (id == "rig-frame") return "F";
    if (id == "rig-frame-all") return "Shift+F";
    if (id == "rig-mirror-edit") return "M";
    if (id == "rig-tween") return "Shift+E";
    if (id == "rig-play") return "Space";
    if (id == "rig-insert" || id == "rig-key") return "I";
    if (id.starts_with("tool-")) {
        for (const auto& item : kRailTools) {
            if (id.substr(5) == item.icon_) {
                return RailKey(item, editing);
            }
        }
    }
#ifdef __APPLE__
    if (id == "tip-@meshDelete") {
        return "⌫";
    }
    if (id == "tip-@loop") {
        return "⌘R";
    }
    if (id == "tip-@bevel" || id == "tip-@profileBevel") {
        return "⌘B";
    }
    if (id == "history-undo") {
        return "⌘Z";
    }
    if (id == "history-redo") {
        return "⇧⌘Z";
    }
    if (id == "tip-@meshXray") {
        return "⌥Z";
    }
    if (id == "tip-@meshInvert") {
        return "⌘I";
    }
    if (id == "tip-@deselectAll") {
        return "⌥A";
    }
    if (id == "import") {
        return "⌘O";
    }
#else
    if (id == "history-undo") {
        return "Ctrl+Z";
    }
    if (id == "history-redo") {
        return "Ctrl+Shift+Z";
    }
    if (id == "tip-@meshXray") {
        return "Alt+Z";
    }
    if (id == "tip-@meshInvert") {
        return "Ctrl+I";
    }
    if (id == "tip-@deselectAll") {
        return "Alt+A";
    }
    if (id == "import") {
        return "Ctrl+O";
    }
    if (id == "tip-@meshDelete") {
        return "Del";
    }
    if (id == "tip-@loop") {
        return "Ctrl+R";
    }
    if (id == "tip-@bevel" || id == "tip-@profileBevel") {
        return "Ctrl+B";
    }
#endif
    if (id == "tip-@extrude") {
        return "Shift+E";
    }
    if (id == "tip-@inset") {
        return "I";
    }
    if (id == "tip-@meshAll") {
        return "A";
    }
    if (id == "orbit-trigger") {
        return "O";
    }
    if (id == "frame-selection") {
        return "F";
    }
    if (id == "frame-all") {
        return "Home";
    }
    if (id == "object-solo" || id == "solo") {
        return "/";
    }
    return {};
}
}

/**
 * @brief Keep the hint out of normal layout and allow longer translated captions.
 * @param animate User motion preference.
 * @return Hidden caption above the workbench.
 */
Node ToolHint::BuildLabel(bool animate, bool right) {
    return Label("", kCaptionSize, kText, "center")
        .Id(std::string(right ? "tool-hint-right" : "tool-hint-left") + (animate ? "" : "-static"))
        .Attr("position", "absolute")
        .PaddingHorizontal(10)
        .Height(26)
        .Radius(6)
        .Background(Tone("#f5121214", "#f7ffffff"))
        .Attr("box-shadow", "inset 0 1px 0 #26ffffff")
        .OnCreate([](UI::Element& label) { label.SetVisible(false); });
}

/** @brief Drop transient state without retaining detached workspace trees. */
void ToolHint::Hide() {
    if (auto label = label_.lock()) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= reveal_) {
            warm_until_ = now + std::chrono::milliseconds(420);
        }
        label->SetVisible(false);
    }
    label_.reset();
    current_.reset();
}

/**
 * @brief Position once per change of target, independently of disabled button routing.
 * @param phase Window enter, motion or leave.
 * @param event Logical client coordinates.
 */
void ToolHint::Pointer(UI::Window::PointerPhase phase, const UI::PointerEvent& event) {
    using Type = UI::PointerEvent::Type;
    if (event.type_ == Type::DOWN) {
        pressed_ = true;
    }
    if (event.type_ == Type::UP || event.type_ == Type::CANCEL) {
        pressed_ = false;
    }
    if (phase == UI::Window::PointerPhase::LEAVE || event.type_ != Type::MOVE || pressed_) {
        Hide();
        return;
    }
    const auto host = host_.lock();
    if (!host) {
        return;
    }
    const auto tool = host->HitTestAccessibility({event.x_, event.y_}).element_;
    if (tool == current_.lock() && tool) {
        return;
    }
    Hide();
    const auto* button = dynamic_cast<const UI::Button*>(tool.get());
    if (!button) {
        return;
    }
    UI::ElementGroup* root   = nullptr;
    bool              rail   = false;
    bool              bar    = false;
    bool              bottom = false;
    for (auto* parent = tool->GetParent(); parent; parent = parent->GetParent()) {
        const auto& id = parent->GetId();
        if (id == "workspace") {
            root = dynamic_cast<UI::ElementGroup*>(parent);
            break;
        }
        rail |= id == "tool-strip";
        bar |= id == "context-bar";
        bottom |= id == "projection-bar";
    }
    const auto& id = tool->GetId();
    /*
     * Caption actions live outside the current page. Mount their hints in that
     * page so they retire automatically when a tab or popup takes focus.
     */
    if (!root && (id == "theme" || id == "language" || id == "tab-all" || id == "tab-new")) {
        root = host->Find<UI::ElementGroup>("workspace").get();
    }
    if (!root || (!rail && !bar && !bottom && !button->GetText().empty() && id != "export" &&
                  id != "solo" && !id.starts_with("cc-level") && !id.starts_with("shade-"))) {
        return;
    }
    const auto info = host->GetAccessibilityNode(*tool);
    if (!info || info->name_.empty()) {
        return;
    }
    const bool        right   = info->bounds_.centerX() > root->GetBounds().width() * .65f;
    const std::string anchor  = right ? "tool-hint-right" : "tool-hint-left";
    auto              label   = root->FindViewById(anchor);
    const bool        animate = label != nullptr;
    if (!label) {
        label = root->FindViewById(anchor + "-static");
    }
    if (!label) {
        return;
    }
    auto name = info->name_;
    if (!button->IsEnabled() && id == "place-on-bed") {
        name += "   ·   " + Translate("@pickMovable");
    }
    if (!button->IsEnabled() && (id == "tool-rotate3d" || id == "tool-scaling") &&
        !root->FindViewById("light-settings") && !root->FindViewById("tip-@cadCommands")) {
        name += "   ·   " + Translate("@pickAtLeastTwo");
    }
    if (id == "select-objects" && button->IsEnabled()) {
        if (name == Translate("@deselectAll")) {
            name += "    ";
            name += Shortcut("tip-@deselectAll");
        } else {
            name += "    A";
        }
    }
    if (id == "tip-@mirrorSource") {
        name = Translate("@mirrorSource");
    }
    if (id.starts_with("cc-level-limit-")) {
        name = Translate("@ccLimit");
    } else if (id.starts_with("cc-level")) {
#ifdef __APPLE__
        name = Translate("@liveCC") + "   " + name + "    ⌥" + name;
#else
        name = Translate("@liveCC") + "   " + name + "    Alt+" + name;
#endif
    }
    const bool surface = bool(root->FindViewById("tip-@cadCommands"));
    if (!surface && button->IsEnabled() &&
        (id == "tip-@bevel" || id == "tip-@profileBevel" || id == "tip-@edgeRound" ||
         id == "tip-@inset" || id == "tip-@extrude" || id == "tip-@loop")) {
        const auto guide = id == "tip-@loop"                                       ? "@cutGuide"
                           : (id == "tip-@edgeRound" || id == "tip-@profileBevel") ? "@bevelGuide"
                                                                                   : "@dragHandle";
        name += "    " + Translate(guide);
    }
    if (surface && id=="frame-selection") name += "    /";
    else if (surface && id=="tip-@edgeRound") name += "    B";
    else if (const auto shortcut = Shortcut(id, rail && root->FindViewById("edit-active")); button->IsEnabled() && !shortcut.empty() &&
        !(surface && (id == "frame-selection" || id == "tip-@bevel" || id == "solo" ||
                      id == "tip-@deselectAll"))) {
        name += "    ";
        name += shortcut;
    }
    const auto  bounds = info->bounds_;
    const float width  = root->GetBounds().width();
    const float height = root->GetBounds().height();
    const bool  above  = bottom || bounds.bottom() + 40.f >= height;
    const float y = rail ? bounds.centerY() - 13 : above ? bounds.top() - 34 : bounds.bottom() + 8;
    const float x = rail  ? bounds.right() + 14
                    : bar ? std::max(74.f, bounds.left())
                          : bounds.left();

    label->SetTextContent(name);
    label->SetAttribute("top", std::to_string(std::max(4.f, y)));
    label->SetAttribute(
        right ? "right" : "left",
        std::to_string(std::max(6.f, right ? width - bounds.right() : x)));
    label->SetVisible(true);
    const auto now   = std::chrono::steady_clock::now();
    const int  delay = now < warm_until_ ? 45 : id.starts_with("sculpt-brush-") ? 350 : 260;
    reveal_          = now + std::chrono::milliseconds(delay);
    if (animate) {
        label->SetOpacity(0);
        if (!label->Animate()
                 .Opacity(1)
                 .Delay(delay)
                 .Duration(90)
                 .Ease(UI::Easing::EaseOut())
                 .Play()) {
            label->SetOpacity(1);
        }
    }
    current_ = tool;
    label_   = label;
}
}
