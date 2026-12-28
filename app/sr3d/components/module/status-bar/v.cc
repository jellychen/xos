/**
 * @file v.cc
 * @brief Describe input hints and units for the active workspace.
 */

#include "v.h"
#include "app/sr3d/event/brush-preview.h"
#include "common/format/format.h"
#include "../layout/v.h"
#include "../base/preview-peek.h"
#include "../tool-rail/m.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "components/ui/intl/localization-manager.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Describe input hints and units for the active workspace.
 * @param state Active workspace and primary tool.
 * @return A detached declaration owned by the caller.
 */
Node StatusBar(const State& state) {
    const int  row       = ActiveRailRow(state);
    const bool handle    = state.handle_tool_ != MeshHandle::NONE;
    const bool measuring = state.ObjectViewport() && state.tool_ == ViewportTool::MEASURE;
    // Show lamp shortcuts only while their handles accept input.
    const bool lamp = state.LampSelected() && state.ShowLightGuides() && !measuring &&
                      (state.lighting_.enabled_ || state.mode_ == Mode::RENDER) &&
                      !state.HandActive() && !state.lighting_.lamps_[state.active_light_].hidden_;
    const bool rail =
        state.ObjectViewport() || (state.mode_ == Mode::EDIT && state.page_ == Page::OBJECT);
    const bool sculpt   = state.SculptSurface();
    const bool shape    = sculpt && state.brush_ == 37 && state.mask_shape_ != 0;
    const auto shortcut = [](Key key, Key action) {
        return Row(5).Height(20).Children(
            Label(key, kCaptionSize, kText, "center")
                .Height(17)
                .PaddingHorizontal(5)
                .Background(kField)
                .Radius(4)
                .Attr("text-vertical-align", "ink-center"),
            Label(action, kCaptionSize, kMuted).Attr("text-vertical-align", "ink-center"));
    };
    const Key primary = state.HandActive()                           ? "@pan"
                        : state.mode_ == Mode::SCULPT                ? "@sculpt"
                        : state.handle_tool_ == MeshHandle::LOOP_CUT ? "@cutGuide"
                        : state.ProfileActive()                      ? "@bevelGuide"
                        : handle                                     ? "@dragHandle"
                        : measuring                                  ? "@measureHint"
                        : rail && row >= 0                           ? kRailTools[row].title_
                                                                     : "@select";
    /*
     * Match the ink center of compact Latin captions and CJK fallback glyphs
     * to the mouse artwork while keeping every hint on the same 20-point line.
     */
    const auto locale = UI::LocalizationManager::GetInstance().GetLocale();
    const bool cjk =
        locale.starts_with("zh") || locale.starts_with("ja") || locale.starts_with("ko");
    const auto text = [cjk](Key caption) {
        const bool latin = !cjk || !caption.starts_with('@');
        return Label(caption, kCaptionSize, kMuted)
            .Attr(latin ? "padding-top" : "padding-bottom", latin ? 3 : 1);
    };
    const auto hint = [&text](Key icon, Key caption, float size = 12) {
        return Row(6).Height(20).Children(Icon(icon, size), text(caption));
    };
    /*
     * Only the active gesture owns the wheel. Keep confirmation visible
     * even when the toolbar has no space for the full hint.
     */
    if (state.Mirroring()) {
        return Row(14).Height(kStatusHeight).PaddingHorizontal(16).Children(
            Icon("edit-mirror", 13),
            Label(state.mirror_pending_ ? "@evaluating" : "@mirrorGuide", kCaptionSize, kText)
                .Attr("text-vertical-align", "ink-center")
                .Attr("flex-shrink", 1)
                .Attr("text-overflow", "ellipsis"),
            shortcut("Enter", "@mirrorApply"), shortcut("Esc", "@cancel"));
    }
    if (state.MeshEditing() && state.handle_tool_ == MeshHandle::KNIFE) {
        return Row(12).Height(kStatusHeight).PaddingHorizontal(16).Children(
            Icon("edit-knife", 14),
            Label(state.pick_through_ ? "@knifeThrough" : "@knifeVisible", kCaptionSize, kText),
            shortcut("⌫", "@knifeBack"), shortcut("Enter", "@knifeApply"), shortcut("Esc", "@cancel"));
    }
    if (state.MeshEditing() && handle) {
        const bool loop = state.handle_tool_ == MeshHandle::LOOP_CUT;
        return Row(12).Height(kStatusHeight).PaddingHorizontal(16).Children(
            Icon(loop ? "mouse-wheel" : "mouse-left", 12),
            Label(loop ? "@cutAim" : primary, kCaptionSize, kText)
                .Id("edit-gesture")
                .Attr("text-vertical-align", "ink-center")
                .Attr("flex-shrink", 1)
                .Attr("text-overflow", "ellipsis"),
            Label("", kCaptionSize, kMuted)
                .Id("edit-amount")
                .Attr("text-vertical-align", "ink-center"),
            Build::If(state.selection_ == 2 && (state.handle_tool_ == MeshHandle::INSET ||
                                               state.handle_tool_ == MeshHandle::EXTRUDE),
                      [&] { return shortcut("Shift", "@meshIndividual"); }),
            shortcut("Esc", "@cancel"),
            Space(),
            Build::If(state.edit_width_ > 720, [&] { return hint("mouse-right", "@rotate"); }),
            Build::If(state.edit_width_ > 840, [&] { return hint("mouse-middle", "@middlePan"); }));
    }
    const auto sites = state.Findings();
    if (PreviewPeek::Available(state) || state.RepairActive() || !sites.empty()) {
        auto hints = Row(14).Height(kStatusHeight).PaddingHorizontal(16);
        if (!sites.empty()) {
            if (sites.size() > 1) {
                hints.Children(shortcut("←", "@previousIssue"), shortcut("→", "@next"));
            }
            hints.Children(shortcut("Esc", "@returnView"));
        } else if (state.preview_) {
            hints.Children(
                shortcut("Space", "@holdCompare").Id("preview-compare-hint"),
                shortcut("Esc", "@cancel"));
        } else {
            hints.Children(shortcut("Esc", state.auditing_ ? "@cancel" : "@returnToObject"));
        }
        return hints.Children(
            Build::If(state.edit_width_ >= 460, [&] { return hint("mouse-right", "@rotate"); }),
            Build::If(state.edit_width_ >= 730, [&] { return hint("mouse-middle", "@middlePan"); }),
            Build::If(state.edit_width_ >= 920, [&] { return hint("mouse-wheel", "@wheelZoom"); }),
            Space(),
            hint("ruler", "mm", 13));
    }
    auto hints =
        Row(14)
            .Height(kStatusHeight)
            .PaddingHorizontal(16)
            .Children(
                Build::If(
                    !sculpt, [&] { return hint("mouse-left", lamp ? "@moveLamp" : primary); }),
                Build::If(lamp, [&] { return shortcut("Shift", "@lampFine"); }),
                Build::If(lamp, [&] { return shortcut("F", "@focus"); }),
                Build::If(
                    lamp && state.edit_width_ >= 515, [&] { return shortcut("Esc", "@cancel"); }),
                Build::If(
                    sculpt,
                    [&] {
                        const auto key = state.StrokeLabel();
                        return Row(6).Height(20).Children(
                            Icon("mouse-left", 12),
                            Label(key, kCaptionSize, kText)
                                .Attr("text-vertical-align", "ink-center")
                                .Id("current-brush-label"));
                    }),
                Build::If(sculpt, [&] { return shortcut("Shift", "@brush0"); }),
                Build::If(
                    sculpt && state.edit_width_ >= 780,
                    [&] { return shortcut("Ctrl", "@invertSculpt"); }),
                Build::If(
                    sculpt && !shape && state.edit_width_ >= 465,
                    [&] {
                        return Row(12).Children(
                            shortcut("F", "@radius"), shortcut("Shift F", "@strength"));
                    }),
                Build::If(
                    sculpt && state.edit_width_ >= 340,
                    [&] {
                        return shortcut("M", state.brush_ == 37 ? "@returnBrush" : "@brush37");
                    }),
                Build::If(
                    sculpt && state.PreviousBrush() >= 0 && state.edit_width_ >= 800,
                    [&] { return shortcut("B", "@previousBrush"); }),
                hint("mouse-right", "@rotate"),
                hint("mouse-middle", "@middlePan"),
                Build::If(
                    !handle && !measuring && (!(sculpt || lamp) || state.edit_width_ >= 680),
                    [&] {
                        return Row(6).Height(20).Children(
                            text("Shift +"), Icon("mouse-right", 12), text("@pan"));
                    }),
                Build::If(
                    handle || measuring,
                    [&] { return Row(6).Height(20).Children(text("Esc"), text("@cancel")); }),
                hint("mouse-wheel", "@wheelZoom"),
                Build::If(
                    !handle && !measuring && state.edit_width_ >= ((sculpt || lamp) ? 1060 : 690),
                    [&] {
                        return Row(6).Height(20).Children(
                            text("Shift +"), Icon("mouse-wheel", 12), text("@pointerZoom"));
                    }),
                Space(),
                hint("ruler", "mm", 13),
                Build::If(state.file_bytes_ > 0, [&] {
                    const auto bytes = state.file_bytes_;
                    const auto size  = bytes < 1000      ? Common::Format("{} B", bytes)
                                       : bytes < 1000000 ? Common::Format("{:.1f} KB", bytes / 1.e3)
                                                         : Common::Format("{:.1f} MB", bytes / 1.e6);
                    return hint("file-box", size, 14);
                }));
    if (!sculpt) {
        return hints;
    }
    auto dial = Row(15)
                    .Height(kStatusHeight)
                    .PaddingHorizontal(16)
                    .Children(
                        Row(5).Children(Icon("mouse-left", 12), shortcut("Enter", "@tintApply")),
                        Row(5).Children(Icon("mouse-right", 12), shortcut("Esc", "@cancel")),
                        shortcut("Shift", "@lampFine"),
                        shortcut("0–9", "@brushNumber"),
                        Build::If(state.edit_width_ >= 560, [&] {
                            return Row(10).Children(shortcut("← →", "±1"), shortcut("↓ ↑", "±5"));
                        }));
    return Build::Column()
        .Height(kStatusHeight)
        .Children(
            std::move(hints).Id("stroke-hints"),
            At(0, 0, 0, kStatusHeight)
                .Width("100%")
                .Id("dial-hints")
                .Attr("opacity", 0)
                .Children(std::move(dial)));
}

/**
 * @brief Exchange footer hints only when a sculpt dial opens or closes.
 * @param root Mounted workspace containing both hint rows.
 * @param events Window-local brush previews.
 * @return Subscription for this workspace generation.
 */
Subscriber::Subscription BindBrushHints(
    UI::ElementGroup&                    root,
    const std::shared_ptr<WindowEvents>& events) {
    const std::weak_ptr<UI::Element> stroke = root.FindViewById("stroke-hints");
    const std::weak_ptr<UI::Element> dial   = root.FindViewById("dial-hints");
    if (stroke.expired() || dial.expired()) {
        return {};
    }
    return events->Subscribe<BrushPreview>(
        [stroke, dial, active = false](const BrushPreview& preview) mutable {
            if (active == preview.active_) {
                return;
            }
            active = preview.active_;
            if (const auto bar = stroke.lock()) {
                bar->SetOpacity(active ? 0.f : 1.f);
            }
            if (const auto bar = dial.lock()) {
                bar->SetOpacity(active ? 1.f : 0.f);
            }
        });
}

}
