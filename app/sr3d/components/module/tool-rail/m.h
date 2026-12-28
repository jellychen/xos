/**
 * @file m.h
 * @brief Keep viewport commands, hints and rail positions in the same order.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_TOOL_RAIL_M_H
#define APP_SR3D_COMPONENTS_MODULE_TOOL_RAIL_M_H

#include "../base/state.h"
#include <string_view>

namespace XOS::Sr3d::Detail {

/** @brief Stable command identity independent of the enum ordinal. */
struct RailTool {
    ViewportTool     tool_;
    std::string_view icon_;
    std::string_view title_;
    std::string_view key_;
};

inline constexpr std::array<RailTool, 6> kRailTools{
    {{ViewportTool::SELECT, "pointer", "@select", "V"},
     {ViewportTool::HAND, "hand", "@handTool", "H"},
     {ViewportTool::MOVE, "move", "@position", "G"},
     {ViewportTool::ROTATE, "rotate3d", "@rotation", "R"},
     {ViewportTool::SCALE, "scaling", "@scale", "S"},
     {ViewportTool::MEASURE, "ruler", "@measure", "T"}}
};

inline constexpr float kRailSize = 32;
inline constexpr float kRailGap  = 4;

/**
 * @brief Match the transformer supported by the current pick.
 * @param state Current workspace.
 * @param tool Requested tool.
 * @return Whether the command can be activated in this context.
 */
[[nodiscard]] inline bool RailEnabled(const State& state, ViewportTool tool) noexcept {
    if (state.page_ != Page::OBJECT || (state.mesh_busy_ && !state.ProfileActive())) {
        return false;
    }
    if (state.ObjectViewport()) {
        if (state.LampSelected() && (tool == ViewportTool::ROTATE || tool == ViewportTool::SCALE)) {
            return false;
        }
        return state.ViewportReady();
    }
    if (state.mode_ != Mode::EDIT || tool == ViewportTool::MEASURE) {
        return false;
    }
    if (state.SurfaceEditing()) return tool == ViewportTool::HAND || tool == ViewportTool::SELECT;
    const bool point = state.selection_ == 0 && state.parts_.size() == 1;
    return !point || (tool != ViewportTool::ROTATE && tool != ViewportTool::SCALE);
}

/**
 * @brief Resolve the single visible selection, keeping the previous tool for larger picks.
 * @param state Current workspace.
 * @return Row in visual order, or -1 for a topology handle.
 */
[[nodiscard]] inline int ActiveRailRow(const State& state) noexcept {
    if (state.handle_tool_ != MeshHandle::NONE) {
        return -1;
    }
    auto tool = state.tool_;
    if (state.mode_ == Mode::EDIT && state.selection_ == 0 && state.parts_.size() == 1 &&
        (tool == ViewportTool::ROTATE || tool == ViewportTool::SCALE)) {
        tool = ViewportTool::MOVE;
    }
    for (int i = 0; i < static_cast<int>(kRailTools.size()); ++i) {
        if (kRailTools[i].tool_ == tool) {
            return i;
        }
    }
    return -1;
}

/**
 * @brief Keep the active workspace's keyboard legend and actual dispatch in sync.
 * @param item Shared vertical rail item.
 * @param editing True only for mesh editing.
 * @return Primary, unmodified keyboard shortcut.
 */
[[nodiscard]] inline std::string_view RailKey(const RailTool& item, bool editing) noexcept {
    if (editing) {
        switch (item.tool_) {
        case ViewportTool::SELECT: return "Q";
        case ViewportTool::MOVE:   return "W";
        case ViewportTool::ROTATE: return "E";
        case ViewportTool::SCALE:  return "R";
        default: break;
        }
    }
    return item.key_;
}

/**
 * @brief Resolve an unmodified key through the same constraints as a click.
 * @param state Current workspace.
 * @param symbol Native key symbol.
 * @return Enabled tool, if any.
 */
[[nodiscard]] inline std::optional<ViewportTool> RailShortcut(
    const State& state,
    uint32_t     symbol) noexcept {
    for (const auto& item : kRailTools) {
        const uint32_t key = RailKey(item, state.MeshEditing()).front();
        // The previous V/G/S accelerators remain unambiguous. R belongs to Scale in edit mode.
        const auto matches = [symbol](uint32_t letter) {
            return symbol == letter || symbol == letter + ('a' - 'A');
        };
        if ((matches(key) || (item.key_ != "R" && matches(item.key_.front()))) &&
            RailEnabled(state, item.tool_)) {
            return item.tool_;
        }
    }
    return std::nullopt;
}

}
#endif
