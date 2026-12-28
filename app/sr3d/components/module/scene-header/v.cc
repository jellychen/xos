/**
 * @file v.cc
 * @brief Provide collection count and filter tools.
 */

#include "v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../button/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Provide collection count and filter tools.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node SceneHeader(const State& state, const Dispatch& send) {
    // Count the document objects and lights independently of the expanded groups.
    const bool  object = state.mode_ == Mode::OBJECT && state.page_ == Page::OBJECT;
    const auto  total  = state.objects_.size();
    std::string count  = std::to_string(total);
    if (state.LightWorkspace()) {
        const auto& lamps = state.lighting_.lamps_;
        count             = std::to_string(total + lamps.size());
        if (total < 10000) {
            std::size_t visible = 0;
            for (int i = 0; i < static_cast<int>(total); ++i) {
                visible += state.Visible(i);
            }
            for (const auto& lamp : lamps) {
                visible += !lamp.hidden_;
            }
            if (state.ObjectSolo() || visible < total + lamps.size()) {
                count = std::to_string(visible) + " / " + count;
            }
        }
    }
    return Row(0)
        .Height(kSectionHeight)
        .Attr("padding-left", 13)
        .Attr("padding-right", 8)
        .Children(
            Label("@scene", kHeadingSize, Tone("#f4f4f6", "#242831"))
                .Attr("text-vertical-align", "ink-center")
                .Attr("flex-shrink", 1)
                .Attr("text-overflow", "ellipsis"),
            Build::Column().Width(5),
            Label(count, kCaptionSize, state.ObjectSolo() ? kText : kMuted, "center")
                .Attr("min-width", 20)
                .PaddingHorizontal(6)
                .Height(18)
                .Background(Tone("#343438", "#eef0f3"))
                .Radius(5),
            Space(),
            Build::If(
                object,
                [&] {
                    const bool selected = !state.scene_extra_.empty() ||
                                          !state.selected_objects_.empty() || state.LampSelected();
                    bool removable = selected;
                    if (!state.scene_extra_.empty()) {
                        int group = -1;
                        for (const auto& row : state.scene_.rows_) {
                            if (row.depth_ <= group) {
                                group = -1;
                            }
                            if (group < 0 && !state.scene_extra_.contains(row.id_)) {
                                continue;
                            }
                            if (row.kind_ == SceneKind::FOLDER && group < 0) {
                                group = row.depth_;
                            } else if (
                                row.kind_ == SceneKind::OBJECT &&
                                (state.objects_[row.index_].locked_ ||
                                 state.Excluded(row.index_))) {
                                removable = false;
                                break;
                            }
                        }
                    }
                    const auto tool = [&](Key icon, Key tip, Command command, bool enabled) {
                        return Glyph(icon, tip, Bind(send, command))
                            .Id(std::string(icon))
                            .IconSize(14)
                            .Width(26)
                            .Height(25)
                            .Enabled(enabled && state.ObjectReady());
                    };
                    return Row(0).Children(
                        tool("tree-locate", "@sceneLocate", Command::SCENE_REVEAL, selected),
                        tool("tree-new", "@sceneNew", Command::SCENE_FOLDER, true),
                        tool("tree-trash", "@sceneDelete", Command::SCENE_REMOVE, removable));
                }),
            Build::If(
                object,
                [&] {
                    const bool solo = state.ObjectSolo();
                    return Glyph(
                               "scan-eye",
                               solo ? "@exitSolo" : "@soloSelection",
                               Bind(send, Command::OBJECT_SOLO),
                               solo)
                        .Id("object-solo")
                        .IconSize(14)
                        .Width(26)
                        .Height(24)
                        .Enabled(state.ObjectReady() && (solo || state.CanRemoveSelection()));
                }),
            Build::If(
                state.mode_ == Mode::EDIT || state.mode_ == Mode::SCULPT,
                [&] {
                    return Button(
                               "@meshSolo",
                               Bind(send, Command::MESH_ISOLATE),
                               "eye",
                               state.Isolated() ? kBlue : kField)
                        .Height(24)
                        .Id("solo");
                }),

            Glyph(
                object ? "scene-actions" : "list-filter",
                object ? "@sceneActions" : "@filter",
                Bind(send, Command::FILTER, -1),
                state.filter_ != 0)
                .IconSize(14)
                .Width(26)
                .Height(25));
}

}
