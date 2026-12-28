/**
 * @file v.cc
 * @brief Provide object insertion and selection controls.
 */

#include "v.h"
#include "../base/toolbar-menu.h"
#include "../button/v.h"
#include "../layout/v.h"
#include "components/ui/intl/localization-manager.h"
#include "components/ui/view/controller/basic/label.h"

#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {

/*
 * Keep the 30-point hit targets and the original width of captioned buttons.
 */
constexpr float kIconGap = 6, kInset = 7.5f, kTarget = 30;
constexpr float kGap = 3, kGroupGap = 8, kArrow = 20;

/**
 * @brief Measure translated toolbar captions with the same fallback fonts as a native button.
 */
class CaptionMeasure final : public UI::Label {
public:

    /**
     * @brief Return the full button width, including the SVG slot and both insets.
     * @param key Localized action caption.
     * @return Intrinsic width rounded up as in UI::Button.
     */
    [[nodiscard]] float Width(Key key) {
        SetText(Translate(key));
        return std::ceil(MeasureContent().width()) + kToolbarIconSize + kIconGap + 2 * kInset;
    }
};

/**
 * @brief Minimum widths for keeping a complete group of captions on screen.
 */
struct GroupWidths {
    /*
     * Reserve the longer state of toggles to avoid changing layout when selection changes.
     */
    std::string locale_;
    float       creation_ = 0;
    float       actions_  = 0;
};

/**
 * @brief Shape each caption once per locale on the UI thread.
 * @return Width requirements for the current catalog, without retaining any UI elements.
 */
[[nodiscard]] const GroupWidths& RequiredWidths() {
    static thread_local GroupWidths widths;
    const auto                      locale = UI::LocalizationManager::GetInstance().GetLocale();
    if (widths.locale_ != locale || widths.creation_ == 0) {
        CaptionMeasure measure;
        measure.SetFontSize(kBodySize);
        widths.locale_   = locale;
        widths.creation_ = std::max(measure.Width("@import"), measure.Width("@modelLoading")) +
                           measure.Width("@add") + measure.Width("@textObject") +
                           measure.Width("@light") + 3 * kGap;
        widths.actions_ = std::max(measure.Width("@meshAll"), measure.Width("@deselectAll")) +
                          measure.Width("@placeOnBed") + kArrow + kTarget + 2 * kGap;
    }
    return widths;
}

}

/**
 * @brief Provide object insertion and selection controls.
 * @param state Current object selection and movement preferences.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node ObjectHeader(const State& state, const Dispatch& send) {
    /*
     * Collapse a whole group at a time. The two entry points for files and primitives
     * stay labelled, and disabled controls keep their original hit rectangles.
     */
    const bool  guides = !state.lighting_.lamps_.empty();
    const auto& widths = RequiredWidths();
    const float space  = state.edit_width_ - 2 * kGroupGap - 1 - (guides ? kTarget + kGap : 0);
    const bool  tools  = widths.creation_ + widths.actions_ <= space;
    const bool  create = widths.creation_ + 3 * kTarget + kArrow + 2 * kGap <= space;
    const auto  action = [&](Key key, Command command, Key icon, bool caption) {
        if (!caption) {
            return Glyph(icon, key, Bind(send, command)).Width(kTarget).IconSize(kToolbarIconSize);
        }
        return Button(key, Bind(send, command), icon)
            .PaddingHorizontal(kInset)
            .IconSize(kToolbarIconSize)
            .IconGap(kIconGap)
            .Attr("text-align", "center");
    };
    const auto popup = [&](const ToolbarMenu& menu, Key title, Key icon, bool caption = true) {
        return action(title, menu.command_, icon, caption).Id(menu.trigger_);
    };
    const bool loading = state.importing_;
    const bool all     = state.AllMovableSelected();
    const bool place   = state.CanRemoveSelection();
    auto       insertion =
        Row(kGap)
            .Id("object-creation")
            .Children(
                popup(kImportMenu, loading ? "@modelLoading" : "@import", "object-import")
                    .Enabled(!loading),
                popup(kPrimitiveMenu, "@add", "add-primitive").Enabled(!loading),
                action("@textObject", Command::ADD_TEXT, "text-tool", create)
                    .Id("add-text")
                    .Attr("accessibility-label", Translate("@textAdd"))
                    .Enabled(state.ObjectReady()),
                popup(kLightMenu, "@light", "object-light", create)
                    .Enabled(
                        state.ObjectReady() && state.lighting_.lamps_.size() < Lighting::kLimit),
                Build::If(guides, [&] {
                    return Glyph(
                               "scan-eye",
                               "@lightGuides",
                               Bind(send, Command::LIGHT_GUIDES),
                               state.ShowLightGuides())
                        .IconSize(kToolbarIconSize)
                        .Width(kTarget)
                        .Enabled(state.LightsReady());
                }));
    auto manipulation =
        Row(kGap)
            .Id("object-actions")
            .Children(
                action(
                    all ? "@deselectAll" : "@meshAll",
                    Command::SELECT,
                    all ? "deselect-all" : "select-area",
                    tools)
                    .Id("select-objects")
                    .Enabled(state.ObjectReady() && state.HasMovableObjects()),
                Row(0).Children(
                    action("@placeOnBed", Command::ALIGN, "place-on-bed", tools)
                        .Id(kPlacementMenu.trigger_)
                        .Enabled(place),
                    Glyph("chevron-down", "@placementOptions", Bind(send, kPlacementMenu.command_))
                        .Id("placement-options")
                        .IconSize(kToolbarChevronSize)
                        .Width(kArrow)
                        .Enabled(place)),
                Glyph("snap", "@snapMm", Bind(send, Command::TOOLS), state.snap_mm_)
                    .Id("snap-mm")
                    .IconSize(kToolbarIconSize)
                    .Width(kTarget));
    return Row(kGroupGap).Children(
        std::move(insertion), HeaderDivider().Height(12), std::move(manipulation));
}

}
