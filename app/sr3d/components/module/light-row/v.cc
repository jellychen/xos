/**
 * @file v.cc
 * @brief Select or hide one light without touching mesh indices.
 */
#include "v.h"
#include "../layout/v.h"
#include "../button/v.h"
#include "../icon/v.h"
#include "common/format/format.h"
#include "app/sr3d/components/module/base/light-label.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Select or hide one light without touching mesh indices.
 * @param state Window snapshot.
 * @param index Document light index.
 * @param last Whether this ends the tree.
 * @param send Window event publisher.
 * @return Detached control declaration.
 */
Node LightRow(const State& state, int index, bool last, const Dispatch& send) {
    const auto& lamp   = state.lighting_.lamps_[index];
    const auto  name   = LampTitle(state.scene_, lamp.kind_, index);
    const bool  active = state.active_light_ == index;
    return Row(3)
        .Height(kSceneRowHeight)
        .Children(
            Icon(last ? "branch-last" : "branch-line", 34).Height(kSceneRowHeight),
            Row(1)
                .Grow(1)
                .Attr("flex-basis", 0)
                .Height(kSceneRowHeight - 4)
                .Radius(6)
                .Background(active ? kSelected : "transparent")
                .Children(
                    Button(name, Bind(send, Command::PICK_LIGHT, index), kLampIcons[lamp.kind_])
                        .Id("scene-light-" + std::to_string(index))
                        .Grow(1)
                        .Height(kSceneRowHeight - 4)
                        .Attr("flex-basis", 0)
                        .Attr("text-align", "left")
                        .Color(lamp.hidden_ ? kMuted : kText)
                        .Enabled(state.LightsReady()),
                    Build::Column()
                        .Width(9)
                        .Height(9)
                        .Radius(4.5f)
                        .Background(Common::Format("#{:06X}", lamp.color_))
                        .Attr("border-width", .5f)
                        .Attr("border-color", Tone("#50ffffff", "#45213751"))
                        .Opacity(lamp.hidden_ ? .4f : 1.f),
                    Glyph(
                        lamp.hidden_ ? "eye-off" : "eye",
                        lamp.hidden_ ? "@showLamp" : "@hideLamp",
                        Bind(send, Command::SHOW_LIGHT, index))
                        .IconSize(14)
                        .Width(28)
                        .Height(28)
                        .Enabled(state.LightsReady()),
                    Glyph("edit-delete", "@remove", Bind(send, Command::REMOVE_LIGHT, index))
                        .IconSize(14)
                        .Width(28)
                        .Height(28)
                        .Enabled(state.LightsReady())));
}

}
