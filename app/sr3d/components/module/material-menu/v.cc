/**
 * @file v.cc
 * @brief Keep auditioning a finish independent from accepting it.
 */
#include "v.h"
#include "../material-kind/v.h"
#include "../material-label/v.h"
#include "../menu-item/v.h"
#include "../label/v.h"
#include "../button/v.h"
#include "../layout/v.h"
#include "../action-layer/v.h"
#include "../icon/v.h"

namespace XOS::Sr3d::Detail {
Node MaterialMenu(const State& state, const Dispatch& send) {
    auto rows = Build::Column().Gap(2);
    if (!state.CanFinish()) {
        return rows;
    }
    const auto& f = state.Surface();
    if (state.menu_ == Menu::FINISH_MAP) {
        static constexpr std::array titles{"@pbrNone", "@pbrNoise", "@pbrBrush", "@pbrWeave"};
        static constexpr std::array icons{"close", "grid3x3", "pbr-fibre", "wire"};
        const auto                  active = f.maps_.at(state.map_channel_).kind_;
        for (int i = 0; i < 4; ++i) {
            rows.Children(
                MenuItem(titles[i], icons[i], Bind(send, Command::FINISH_MAP, i), active == i));
        }
        rows.Children(
            Divider(),
            MenuItem("@pbrLoad", "import-model", Bind(send, Command::FINISH_LOAD), active == 4));
        return rows;
    }
    const auto current = std::make_shared<int>(-1);
    const auto kind    = state.finish_library_.value_or(f.kind_);
    rows.Width(288).Children(MaterialKinds(kind, send), Divider());
    for (int i = 0; i < 4; ++i) {
        const auto title  = PresetTitle(int(kind), i);
        const bool active = kind == f.kind_ && i == f.preset_;
        rows.Children(Row(7)
                          .PaddingHorizontal(8)
                          .Height(36)
                          .Radius(6)
                          .Background(active ? kSelected : "transparent")
                          .Children(
                              FinishBall(state.PresetCandidate(i), 23),
                              Label(title).Grow(1),
                              Build::If(active, [] { return Icon("check", 14); }),
                              ActionLayer(title, Bind(send, Command::PRESET, i))
                                  .OnCreate<UI::Element>([send, i, current](UI::Element& el) {
                                      auto audition = [send, i, current](UI::ViewEvent&) {
                                          if (*current != i) {
                                              *current = i;
                                              send(Command::FINISH_HOVER, i);
                                          }
                                      };
                                      el.AddEventListener("pointer-move", audition);
                                      el.AddEventListener("focus", audition);
                                  })));
    }
    return rows;
}
}
