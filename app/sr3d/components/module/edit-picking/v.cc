/**
 * @file v.cc
 * @brief Keep picking depth and its shortcut accessible across edit tools.
 */
#include "v.h"
#include "../action-layer/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../icon/v.h"
#include "../base/mesh-count.h"
#include "../section/v.h"
#include "../toggle-cell/v.h"

namespace XOS::Sr3d::Detail {

namespace {

/** @brief Limit hover and activation to the picking row. */
Node PickingRow(const State& state, const Dispatch& send) {
#ifdef __APPLE__
    constexpr auto shortcut = "⌥ Z";
#else
    constexpr auto shortcut = "Alt + Z";
#endif
    const bool through = state.pick_through_;
    const bool knife   = state.handle_tool_ == MeshHandle::KNIFE;
    const auto title   = knife ? "@knifeThrough" : "@meshXray";
    const auto hint    = knife ? (through ? "@cutAllLayers" : "@knifeVisible")
                               : (through ? "@pickAllLayers" : "@pickVisibleOnly");
    const auto name = Translate(title) + " · " + Translate(through ? "@settingOn" : "@settingOff") +
                      " · " + Translate(hint) + "   " + shortcut;
    return Build::Column()
        .Id("edit-picking")
        .Opacity(state.mesh_busy_ ? .55f : 1.f)
        .Children(
            Row(7).Height(26).Children(
                Icon("edit-xray", 15),
                Label(title, kBodySize)
                    .Grow(1).Attr("flex-basis", 0).Attr("text-overflow", "ellipsis"),
                Label(shortcut, kCaptionSize, Tone("#d3d3d7", "#3e4754"), "center")
                    .PaddingHorizontal(6).Height(18).Attr("min-width", 38).Background(kField).Radius(4),
                SwitchMark(through, "edit-picking-thumb")),
            Label(hint, kCaptionSize, through ? kAccent : kMuted)
                .Attr("padding-left", 22).Attr("wrap", true).Height("auto"),
            ActionLayer(name, Bind(send, Command::MESH_XRAY))
                .Id("tip-@meshXray").Radius(5).Enabled(!state.mesh_busy_));
}

}

/** @brief Keep the current domain and its depth policy together. */
Node EditPicking(const State& state, const Dispatch& send) {
    const auto domain = std::array{"@point", "@line", "@face"}[state.selection_];
    const auto symbol = std::array{"edit-vertex", "edit-edge", "edit-face"}[state.selection_];
    auto count = Label(
        MeshCount(state.parts_.size()),
        kCaptionSize,
        state.parts_.empty() ? kMuted : Tone("#ffcb81", "#9a4705"), "center")
        .Id("edit-count")
        .Height(19)
        .Attr("min-width", 22)
        .PaddingHorizontal(6)
        .Radius(5)
        .Background(state.parts_.empty() ? kField : Tone("#473727", "#fff0df"));
    auto info = Build::Column().Gap(4).Children(
        Row(7).Id("edit-domain").Height(26).Children(
            Icon(symbol, 15),
            Label(domain, kBodySize),
            std::move(count),
            Space(),
            Label("Shift", kCaptionSize, Tone("#d3d3d7", "#3e4754"), "center")
                .Id("domain-shift")
                .Background(kField)
                .Radius(4)
                .Height(18).Width(38),
            Label("@meshToggle", kCaptionSize, kMuted)
                .Id("domain-hint")
                .Attr("flex-shrink", 1)
                .Attr("text-overflow", "ellipsis")));
    info.Children(PickingRow(state, send));
    if (state.mesh_error_ && !state.CanInspectSubdivision()) {
        info.Children(
            Label("@editRejected", kCaptionSize, Tone("#ffbd72", "#9a4705")).Attr("wrap", true).Height("auto"));
    }
    if (state.objects_[state.active_].generator_) {
        info.Children(
            SectionRule(),
            Label("@convertHint", kCaptionSize, kMuted).Attr("wrap", true).Height("auto"));
    }
    return Section("@meshSelection", "mesh", std::move(info));
}

}
