/**
 * @file v.cc
 * @brief Switch between editable resolutions without changing the brush profile.
 */
#include "v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../section/v.h"
#include "../button/v.h"
#include "app/sr3d/model/sculpt-levels.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Offer stored levels and one affordable subdivision step.
 * @param state Current document snapshot.
 * @param send Publisher scoped to this window.
 * @return Inspector controls for the selected mesh.
 */
Node SculptResolution(const State& state, const Dispatch& send) {
    const auto& version   = state.objects_[state.active_].version_;
    const auto* levels    = version ? version->levels_.get() : nullptr;
    const int   active    = levels ? levels->active_ : 0;
    const int   highest   = levels ? levels->highest_ : 0;
    const auto& top       = levels && highest != active ? levels->layers_[highest]
                            : version                   ? version->cage_
                                                        : nullptr;
    const bool  available = !state.mesh_busy_ && state.CanEdit();
    const bool  canAdd    = !top || top->corners_.size() <= 1500000;
    auto        row       = Row(2).Padding(3).Radius(7).Background(Tone("#19191b", "#eef0f3"));
    for (int i = 0; i <= SculptLevels::kMaximum; ++i) {
        row.Children(LevelButton(i, Bind(send, Command::SCULPT_LEVEL, i), active == i)
                         .Id("sculpt-resolution-" + std::to_string(i))
                         .Height(26)
                         .PaddingHorizontal(0)
                         .Grow(1)
                         .Attr("flex-basis", 0)
                         .Enabled(available && (i <= highest || (canAdd && i == highest + 1))));
    }
    auto body = Build::Column().Gap(7).Children(std::move(row));
    if (levels) {
        body.Children(
            Label("@levelsHint", kCaptionSize, kMuted).Height("auto").Attr("wrap", true),
            Button("@bakeLevels", Bind(send, Command::SCULPT_LEVEL, -1), "check", kField)
                .Id("apply-sculpt-resolution")
                .Height(28)
                .IconSize(14)
                .Enabled(available && active == highest));
        if (state.mesh_error_) {
            body.Children(Label("@sculptFailed", kCaptionSize, Tone("#ffbf75", "#9a4705")).Height(22));
        }
    }
    return Section("@sculptLevels", "edit-subdivide", std::move(body));
}
}
