/**
 * @file v.cc
 * @brief Present the three independent brush symmetry switches.
 */

#include "v.h"
#include "../layout/v.h"
#include "../button/v.h"
#include "../label/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Present the three independent brush symmetry switches.
 * @param state Current brush constraints.
 * @param send Workspace command sink.
 * @return Detached layout declaration.
 */
Node MirrorAxes(const State& state, const Dispatch& send) {
    auto axes = Row(1).Height(27).Radius(5).Attr("clip-to-outline", true).Background(Tone("#191a1d", "#dde2e9"));
    for (int index = 0; index < 3; ++index) {
        const bool selected = state.symmetry_ & (1 << index);
        const auto axis     = std::array{"X", "Y", "Z"}[index];
        axes.Children(
            AxisButton(index, Bind(send, Command::SYMMETRY, index), selected ? kBlue : Tone("#333437", "#eef0f3"))
                .Id("mirror-" + std::to_string(index))
                .Width(34)
                .Height(27)
                .Radius(0)
                .PaddingHorizontal(0)
                .Attr("raised", false)
                .Attr("accessibility-label", Translate("@symmetry") + " " + axis)
                .Attr("box-shadow", "inset 0 1px 0 #14ffffff")
                .Attr("hover-border-color", "transparent")
                .Attr("pressed-border-color", "transparent")
                .Color(selected ? "#ffffff" : Tone("#dedfe4", "#3e4754")));
    }
    return Row(9).Children(
        Label("@symmetry", kBodySize, kMuted).Attr("text-vertical-align", "ink-center"),
        std::move(axes));
}

}
