/**
 * @file v.cc
 * @brief Expose mutually exclusive selection, navigation and transform tools.
 */

#include "v.h"
#include "m.h"
#include "../layout/v.h"
#include "../button/v.h"
#include <string>

namespace XOS::Sr3d::Detail {

/**
 * @brief Expose mutually exclusive selection, navigation and transform tools.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node ToolRail(const State& state, const Dispatch& send) {
    auto rail =
        Build::Column().Padding(kRailGap).Gap(kRailGap).Radius(9).Background(Tone("#202124", "#fcfcfd")).Attr(
            "clip-to-outline", true);
    const int active = ActiveRailRow(state);
    if (active >= 0) {
        rail.Children(At(kRailGap, kRailGap + active * (kRailSize + kRailGap), kRailSize, kRailSize)
                          .Id("tool-active")
                          .Background(kBlue)
                          .Radius(6)
                          .Attr("box-shadow", "inset 0 1px 0 #25ffffff"));
    }
    int row = 0;
    for (const auto& item : kRailTools) {
        if (item.tool_ == ViewportTool::MEASURE && !state.ObjectViewport()) {
            continue;
        }
        rail.Children(RailButton(
                          item.icon_,
                          item.title_,
                          Bind(send, Command::TOOL, static_cast<int>(item.tool_)),
                          row == active)
                          .Id("tool-" + std::string(item.icon_))
                          .Enabled(RailEnabled(state, item.tool_))
                          .Width(kRailSize)
                          .Height(kRailSize));
        ++row;
    }
    return rail;
}

}
