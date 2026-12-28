/**
 * @file v.cc
 * @brief Provide a single horizontal strip of domain-aware topology tools.
 */
#include "v.h"
#include "../base/edit-tool.h"
#include "../base/toolbar-menu.h"
#include "../layout/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../menu-item/v.h"
#include "../section/v.h"
#include "../scroll-pane/v.h"
#include "app/sr3d/model/topology.h"
#include "components/ui/backend/pointer-event.h"
#include <algorithm>
#include <vector>

namespace XOS::Sr3d::Detail {
namespace {
using Action = MeshAction;

/**
 * @brief Keep related actions together without a second toolbar container.
 * @return One thin separator with breathing space.
 */
Node Separator() {
    return Row(0).Width(9).Center().Children(HeaderDivider());
}

/**
 * @brief Use a compact glyph with a localized hover caption.
 * @param name Catalog name or literal.
 * @param icon SVG resource stem.
 * @param action Owning window action.
 * @param enabled Whether the current selection is eligible.
 * @param active Whether this is a selected mode.
 * @return Fixed-width accessible icon button.
 */
Node Tool(Key name, Key icon, const Click& action, bool enabled = true, bool active = false) {
    return Glyph(icon, name, action, active)
        .Id("tip-" + std::string(name))
        .Width(30)
        .Height(30)
        .IconSize(kToolbarIconSize)
        .Attr("hover-border-color", "transparent")
        .Attr("hover-background", active ? "#246cc9" : Tone("#414145", "#dde2e9"))
        .Enabled(enabled);
}

/**
 * @brief Replace the local tool group with a source axis and direction while mirroring.
 * @param state Local symmetry settings.
 * @param send Window-local dispatcher.
 * @return Inline symmetry controls.
 */
Node MirrorStrip(const State& state, const Dispatch& send) {
    auto row = Row(4).Id("edit-quick");
    auto axes = Row(2).Padding(2).Radius(7).Background(Tone("#19191b", "#eef0f3"));
    for (int i = 0; i < 3; ++i) {
        axes.Children(
            AxisButton(i, Bind(send, Command::MESH_AXIS, i), state.axis_ == i ? kBlue : "transparent")
                .Id("mirror-axis-" + std::to_string(i))
                .Width(30)
                .Height(26)
                .Radius(5)
                .PaddingHorizontal(0));
    }
    row.Children(std::move(axes));
    const std::string axis(1, "XYZ"[state.axis_]);
    row.Children(
        Separator(),
        Button(
            (state.positive_ ? "+" : "−") + axis + "  →  " + (state.positive_ ? "−" : "+") + axis,
            Bind(send, Command::MESH_SIDE, state.positive_ ? 1 : 0),
            "edit-mirror",
            kField)
            .Id("tip-@mirrorSource"));
    if (state.edit_width_ >= 685) {
        row.Children(Label("@seam", kCaptionSize, kMuted).PaddingHorizontal(5));
    }
    row.Children(
        Row(0).Background(kField).Radius(6).Children(
            Glyph("chevron-left", "−", Bind(send, Command::MESH_TOLERANCE, -1))
                .Width(22)
                .IconSize(kToolbarChevronSize)
                .Enabled(state.tolerance_ > 0),
            Label(
                std::array{"0 mm", "0.0001 mm", "0.001 mm", "0.01 mm", "0.1 mm"}[state.tolerance_],
                kBodySize,
                kText,
                "center")
                .Width(74),
            Glyph("chevron-right", "+", Bind(send, Command::MESH_TOLERANCE, 1))
                .Id("mirror-tolerance-more")
                .Width(22)
                .IconSize(kToolbarChevronSize)
                .Enabled(state.tolerance_ < 4)));
    return row;
}

/** @brief Use one ordered action list and the same split point for the strip and popup. */
Node EditTools(const State& state, const Dispatch& send, Node bar, std::optional<float> height) {
    const bool popup = height.has_value();
    const auto entry = [&](Key title, Key icon, const Click& click, bool enabled, bool active = false) {
        return popup ? MenuItem(title, icon, click, std::nullopt, 15, enabled)
                     : Tool(title, icon, click, enabled, active);
    };
    const auto        count = state.parts_.size();
    std::vector<Node> tools;
    const auto        add = [&](Key name, Key icon, Action action, bool enabled) {
        tools.emplace_back(entry(
            name,
            icon,
            Bind(send, Command::MESH_ACTION, static_cast<int>(action)),
            enabled && !state.mesh_busy_));
        if (!enabled) {
            const auto requirement =
                action == Action::MERGE ? "@pickAtLeastTwo"
                       : (action == Action::CONNECT || action == Action::BRIDGE || action == Action::PATH)
                           ? "@pickPair"
                           : "@pickParts";
            tools.back().Attr(
                "accessibility-label", Translate(name) + "   ·   " + Translate(requirement));
        }
    };
    const auto handle = [&](MeshHandle tool) {
        const auto [name, icon] = DescribeTool(tool);
        tools.emplace_back(entry(
            name,
            icon,
            Bind(send, Command::MESH_HANDLE, static_cast<int>(tool)),
            (count || tool == MeshHandle::LOOP_CUT) && !state.mesh_busy_,
            state.handle_tool_ == tool));
        if (tool == MeshHandle::BEVEL && state.selection_ == 1 && count) {
            tools.back().Id("tip-@profileBevel");
        }
        if (!count && tool != MeshHandle::LOOP_CUT) {
            tools.back().Attr(
                "accessibility-label", Translate(name) + "   ·   " + Translate("@pickParts"));
        }
    };
    const bool edge = state.selection_ == 1;
    int secondaryStart = -1;
    if (state.selection_ == 0) {
        handle(MeshHandle::BEVEL);
        add("@merge", "edit-merge", Action::MERGE, count >= 2);
        add("@join", "link2", Action::CONNECT, count == 2);
    } else if (edge) {
        add("@meshLoop", "edit-loop", Action::LOOP, count);
        handle(MeshHandle::BEVEL);
        handle(MeshHandle::ROUND);
        handle(MeshHandle::LOOP_CUT);
        add("@split", "edit-split", Action::SPLIT, count);
        add("@meshBoundary", "edit-boundary", Action::BOUNDARY, true);
        tools.back().Id("tip-edge-boundary");
        secondaryStart = static_cast<int>(tools.size());
        add("@dissolve", "edit-dissolve", Action::DISSOLVE, count);
        add("@meshBridge", "edit-bridge", Action::BRIDGE, count == 2);
        add("@meshFlip", "edit-flip", Action::FLIP, count);
        add("@meshCoplanar", "edit-coplanar", Action::COPLANAR, true);
        add("@meshCollapse", "edit-collapse", Action::COLLAPSE, count);
    } else {
        handle(MeshHandle::INSET);
        handle(MeshHandle::EXTRUDE);
        add("@merge", "edit-merge", Action::MERGE, count >= 2);
        add("@meshCenter", "edit-poke", Action::SPLIT, count);
        secondaryStart = static_cast<int>(tools.size());
        add("@meshPlanar", "edit-flatten", Action::PLANAR, count);
        add("@meshCircle", "edit-circularize", Action::CIRCLE, count);
        add("@meshTriangulate", "edit-triangle", Action::TRIANGULATE, count);
        add("@meshCollapse", "edit-collapse", Action::COLLAPSE, count);
        add("@meshSolid", "square-stack", Action::SOLIDIFY, true);
        add("@extract", "edit-extract", Action::EXTRACT, count);
    }
    const auto selectionStart = static_cast<int>(tools.size());
    add("@meshAll", "square-dashed", Action::ALL, true);
    add("@meshInvert", "blend", Action::INVERT, true);
    tools.emplace_back(
        entry("@deselectAll", "deselect-all", Bind(send, Command::MESH_CLEAR), count));
    // Keep the selection actions at the same edge across domains and overflow sizes.
    const int pinned = state.edit_width_ >= 520 ? 3 : 0;
    std::vector<Node> selection;
    for (int i = 0; i < pinned; ++i) {
        selection.emplace_back(std::move(tools[selectionStart + i]));
    }
    tools.erase(tools.begin() + selectionStart, tools.begin() + selectionStart + pinned);
    add("@meshBoundary", "edit-boundary", Action::BOUNDARY, true);
    add("@meshLinked", "edit-connected", Action::LINKED, count);
    add("@meshPath", "edit-path", Action::PATH, count == 2);
    add("@meshGrow", "edit-grow", Action::GROW, count);
    add("@meshShrink", "edit-shrink", Action::SHRINK, count);
    add("@meshDelete", "edit-delete", Action::REMOVE, count);
    const int  total   = static_cast<int>(tools.size());
    const auto width   = state.edit_width_ - (pinned ? pinned * 32 + 11 : 0);
    const auto separator = [&](int i) {
        return i == secondaryStart || i == selectionStart || i == total - 1;
    };
    // Four modes, their divider, the trailing mirror tool and its divider.
    const float available = width - 4 * 32 - 11 - 32 - 11;
    const auto extent = [&](int n) {
        int used = n * 32;
        for (int i = 1; i < n; ++i) {
            if (separator(i)) used += 11;
        }
        return used;
    };
    int visible = total;
    if (extent(total) > available) {
        while (visible > 0 && extent(visible) + 32 > available) --visible;
    }
    if (popup) {
        auto list = Build::Column().Gap(2).Id("edit-overflow");
        int rows = 0;
        for (int i = visible; i < total; ++i) {
            if (i > visible && separator(i)) {
                list.Children(SectionRule());
                rows += 3;
            }
            list.Children(std::move(tools[i]));
            rows += 32;
        }
        if (rows > *height) {
            return ScrollPane("edit-overflow-scroll").Height(*height).Children(std::move(list));
        }
        return list;
    }
    auto strip = Row(2).Id("edit-quick");
    for (int i = 0; i < visible; ++i) {
        if (i && separator(i)) strip.Children(Separator());
        strip.Children(std::move(tools[i]));
    }
    bar.Children(std::move(strip), Space());
    if (visible < total) {
        bar.Children(Tool("@cadMore", "cad-more", Bind(send, kEditMoreMenu.command_),
                          !state.mesh_busy_, state.menu_ == kEditMoreMenu.menu_));
    }
    if (!selection.empty()) {
        bar.Children(Separator());
        for (auto& tool : selection) {
            bar.Children(std::move(tool));
        }
    }
    bar.Children(
        Separator(), Tool("@meshMirror", "edit-mirror", Bind(send, Command::OPERATOR, -1)));
    return bar;
}

}

/**
 * @brief Place component modes, editing and selection actions on one line.
 * @param state Selected domain, selection count and available canvas width.
 * @param send Per-window command dispatcher.
 * @return Single intrinsic-width toolbar.
 */
Node EditHeader(const State& state, const Dispatch& send) {
    const auto& object = state.objects_[state.active_];
    auto        bar    = Row(2).Grow(1);
    const bool knife = state.handle_tool_ == MeshHandle::KNIFE;
    const int active = knife ? 3 : state.selection_;
    bar.Children(At(32.f * active, 0, 30, 30)
                     .Id("edit-active")
                     .Radius(6)
                     .Background(kSelected)
                     .Attr("box-shadow", "inset 0 1px 0 #25ffffff"));
    for (int i = 0; i < 3; ++i) {
        const auto name = std::array{"@point", "@line", "@face"}[i];
        const auto icon = std::array{"edit-vertex", "edit-edge", "edit-face"}[i];
        const auto select =
            Bind(send, std::array{Command::VERTEX, Command::EDGE, Command::FACE}[i]);
        bar.Children(
            Tool(name, icon, select)
                .OnCreate([select](UI::Element& button) {
                    /*
                     * A mesh result can replace the strip between press and release.
                     * Consume the press so the button cannot also activate on release.
                     * Keyboard and accessibility activation still use the click action.
                     */
                    button.SetPointerHandler([select](const UI::PointerEvent& event) {
                        if (event.type_ != UI::PointerEvent::Type::DOWN ||
                            event.button_ != UI::PointerEvent::Button::PRIMARY) {
                            return false;
                        }
                        select();
                        return true;
                    });
                })
                .Attr(
                    "hover-background",
                    active == i ? "#302879e0" : Tone("#414145", "#dde2e9"))
                .Attr("accessibility-label", Translate(name) + "   " + std::to_string(i + 1)));
    }
    if (!object.generator_ && !state.Mirroring()) {
        bar.Children(Tool("@freeKnife", "edit-knife",
                          Bind(send, Command::MESH_HANDLE, static_cast<int>(MeshHandle::KNIFE)),
                          !state.mesh_busy_)
                         .Attr("accessibility-label", Translate("@freeKnife") + "   4 / K"));
    }
    bar.Children(Separator());
    if (knife) {
        return bar.Children(
            Row(2).Id("edit-quick").Children(
                Tool("@knifePolyline", "edit-polyline", Bind(send, Command::KNIFE_SHAPE, 0),
                     !state.mesh_busy_, !state.knife_shape_).Id("tip-knife-path"),
                Tool("@cadCircle", "cad-circle", Bind(send, Command::KNIFE_SHAPE, 1),
                     !state.mesh_busy_, state.knife_shape_ == 1),
                Tool("@cadPolygon", "cad-hexagon", Bind(send, Command::KNIFE_SHAPE, 2),
                     !state.mesh_busy_, state.knife_shape_ == 2),
                Separator(),
                Tool("@knifeBack", "undo2", Bind(send, Command::KNIFE_BACK), !state.mesh_busy_),
                Tool("@cancel", "close", Bind(send, Command::MESH_HANDLE, 0), !state.mesh_busy_),
                Primary("@knifeApply", "check", Bind(send, Command::KNIFE_COMMIT))
                    .Height(30).Enabled(!state.mesh_busy_)));
    }
    if (state.Mirroring()) {
        return bar.Children(MirrorStrip(state, send));
    }
    if (object.generator_) {
        return bar.Children(Button("@convertMesh", Bind(send, Command::CONVERT_MESH), "mesh", kBlue)
                                .Id("edit-quick"));
    }
    return EditTools(state, send, std::move(bar), std::nullopt);
}

Node EditMoreMenu(const State& state, const Dispatch& send, float height) {
    return EditTools(state, send, Build::Column(), std::max(30.f, height));
}

}
