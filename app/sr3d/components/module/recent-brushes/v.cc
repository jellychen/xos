/**
 * @file v.cc
 * @brief Keep recent brushes and the B shortcut together in use order.
 */
#include "v.h"
#include "../brush-button/v.h"
#include "../layout/v.h"
#include "../label/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Render recent brushes without changing their stable command IDs.
 * @param state Current window's recent tools and level restrictions.
 * @param send Document command publisher.
 * @return Row of available brush actions.
 */
Node RecentBrushes(const State& state, const Dispatch& send) {
    /*
     * Match the circular toolbar targets while keeping the compact header height.
     */
    constexpr float kButtonSize = 30;
    auto            row         = Row(3).Id("recent-brushes");
    const int       previous    = state.PreviousBrush();
    row.Children(Label("@recentBrushes", kCaptionSize, kMuted).Attr("padding-right", 4));
    for (const int index : state.recent_brushes_) {
        if (index < 0 || (index == 17 && state.HasSculptLevels())) {
            continue;
        }
        const auto suffix = std::to_string(index);
        auto       title  = Translate("@brush" + suffix);
        if (index == previous) {
            title += "  B";
        }
        row.Children(BrushButton(index, title, send, false)
                         .Id("recent-brush-" + suffix)
                         .Width(kButtonSize)
                         .Height(kButtonSize)
                         .Radius(kButtonSize * .5f)
                         .IconSize(23));
    }
    return row;
}
}
