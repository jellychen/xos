/**
 * @file v.cc
 * @brief Insert a punctual or rectangular light into the active viewport.
 */
#include "v.h"
#include "../button/v.h"
#include "../menu-item/v.h"
#include "../action-layer/v.h"
#include "../icon/v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../scroll-pane/v.h"
#include "../base/light-label.h"

#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Insert a punctual or rectangular light into the active viewport.
 * @param state Current document selection and light names.
 * @param send Window event publisher.
 * @return Detached control declaration.
 */
Node LightMenu(const State& state, const Dispatch& send) {
    const auto& lamps = state.lighting_.lamps_;
    const bool  list  = state.mode_ == Mode::RENDER && !lamps.empty();
    auto        rows  = Build::Column().Gap(2);
    if (list) {
        // Keep creation actions stationary even in scenes with dozens of emitters.
        std::array<Key, Lighting::kLimit> aliases{};
        for (const auto& row : state.scene_.rows_) {
            if (row.kind_ == SceneKind::LIGHT && std::size_t(row.index_) < aliases.size()) {
                aliases[row.index_] = row.alias_;
            }
        }
        auto sources = Build::Column().Gap(2);
        for (int i = 0; i < static_cast<int>(lamps.size()); ++i) {
            const auto& lamp = lamps[i];
            const auto  name = LampName(lamp.kind_, i, aliases[i]);
            const bool  on   = state.LampSelected() && state.active_light_ == i;
            auto        pick = ActionLayer(name, Bind(send, Command::PICK_LIGHT, i));
            if (on) {
                pick.Id("menu-current");
            }
            sources.Children(Row(8)
                                 .Height(30)
                                 .PaddingHorizontal(8)
                                 .Radius(6)
                                 .Background(on ? kSelected : "transparent")
                                 .Attr("hover-background", on ? kSelected : Tone("#404044", "#dfe4eb"))
                                 .Transition()
                                 .Children(
                                     Icon(kLampIcons[lamp.kind_], 15),
                                     Label(name, kBodySize, lamp.hidden_ && !on ? kMuted : kText)
                                         .Grow(1)
                                         .Attr("max-width", 156)
                                         .Attr("flex-shrink", 1)
                                         .Attr("text-overflow", "ellipsis"),
                                     Build::If(lamp.hidden_, [] { return Icon("eye-off", 13); }),
                                     Build::If(on, [] { return Icon("check", 14); }),
                                     std::move(pick)));
        }
        if (lamps.size() > 6) {
            rows.Width(202).Children(
                ScrollPane("lamp-list").Height(190).Children(std::move(sources)));
        } else {
            rows.Attr("min-width", 136).Children(std::move(sources));
        }
        rows.Children(
            Build::Column().PaddingVertical(5).Children(Divider()),
            Label("@addLamp", kCaptionSize, kMuted).PaddingHorizontal(8));
    }
    for (int i = 0; i < static_cast<int>(kLampTitles.size()); ++i) {
        rows.Children(MenuItem(
            kLampTitles[i],
            kLampIcons[i],
            Bind(send, Command::ADD_LIGHT, i),
            std::nullopt,
            15,
            lamps.size() < Lighting::kLimit));
    }
    return rows;
}

}
