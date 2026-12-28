/**
 * @file v.cc
 * @brief Combine brush, mask and reconstruction groups.
 */

#include "v.h"
#include "../base/sculpt-bar.h"
#include "../layout/v.h"
#include "app/sr3d/model/mesh-version.h"
#include "../mirror-axes/v.h"
#include "../section/v.h"
#include "../sculpt-shortcuts/v.h"
#include "../recent-brushes/v.h"
#include "../brush-settings/v.h"
#include "../voxel-settings/v.h"
#include "../sculpt-mask/v.h"
#include "../sculpt-matcap/v.h"
#include "../sculpt-levels/v.h"
#include "../sculpt-paint/v.h"
#include "app/sr3d/model/sculpt-channels.h"
#include "../label/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Combine brush, mask and reconstruction groups.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node SculptProperties(const State& state, const Dispatch& send) {
    const bool      previous = state.PreviousBrush() >= 0;
    const SculptBar bar(state.edit_width_, state.brush_, previous);
    const bool      mirror  = !bar.axes_;
    const bool      tools   = !bar.tools_;
    const bool      recent  = previous && !bar.recent_;
    const auto&     version = state.objects_[state.active_].version_;
    const bool      cage    = version && version->level_ > 0;
    return Build::Column().Gap(kPanelGap).Children(
        Build::If(
            mirror || tools || recent || cage,
            [&] {
                return SectionSurface().PaddingVertical(4).Gap(2).Children(
                    Build::If(
                        cage,
                        [&] {
                            return Label(
                                       Translate("@controlCage") + " · L" +
                                           std::to_string(version->level_),
                                       kCaptionSize,
                                       kAccent)
                                .Height(23);
                        }),
                    Build::If(
                        mirror || tools,
                        [&] {
                            if (!mirror) {
                                return SculptShortcuts(state, send, true);
                            }
                            return Row(4).Height(30).Children(
                                Build::If(tools, [&] { return SculptShortcuts(state, send); }),
                                Space(),
                                Build::If(mirror, [&] { return MirrorAxes(state, send); }));
                        }),
                    Build::If(recent, [&] { return RecentBrushes(state, send); }));
            }),
        Build::If(
            state.PaintBrush() || state.brush_ == 38, [&] { return SculptPaint(state, send); }),
        Build::If(
            state.brush_ == 37 ||
                HasLayer(state.objects_[state.active_].version_, SculptLayer::MASK),
            [&] { return SculptMask(state, send); }),
        Build::If(
            state.brush_ != 37 || state.mask_shape_ == 0,
            [&] { return BrushSettings(state, send); }),
        SculptMatcap(state, send),
        Build::If(
            !state.objects_[state.active_].version_ ||
                !state.objects_[state.active_].version_->level_,
            [&] { return SculptResolution(state, send); }),
        Build::If(!state.HasSculptLevels(), [&] { return VoxelSettings(state, send); }));
}

}
