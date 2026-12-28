/**
 * @file v.cc
 * @brief Review whole-mesh voxel reconstruction parameters.
 */

#include "v.h"
#include "../label/v.h"
#include "../section/v.h"
#include "../button/v.h"
#include "../property-cell/v.h"
#include "../transform-field/v.h"
#include "app/sr3d/model/sculpt.h"
#include "../candidate-review/v.h"
#include "../toggle-cell/v.h"
#include "../layout/v.h"
#include <cmath>
#include <cstdio>

namespace XOS::Sr3d::Detail {

/**
 * @brief Review whole-mesh voxel reconstruction parameters.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node VoxelSettings(const State& state, const Dispatch& send) {
    using Error       = Reconstruction::Error;
    const auto& voxel = state.reconstruction_;
    auto        body  = Build::Column().Gap(6);
    if (state.preview_) {
        char number[48]{};
        const auto requested = kVoxelSizes[state.voxel_];
        if (std::abs(requested - voxel.spacing_) > requested * .001f) {
            std::snprintf(number, sizeof(number), "%.4g → %.4g mm", requested, voxel.spacing_);
        } else {
            std::snprintf(number, sizeof(number), "%.4g mm", voxel.spacing_);
        }
        body.Children(Row(6).Height(21).Children(
            Label("@actualGrid", kCaptionSize, kMuted), Space(), Label(number, kBodySize, kText)));
        body.Children(Label(
            voxel.solid_    ? "@solidPreview"
            : voxel.sealed_ ? "@sealed"
                            : "@gridRisk",
            kCaptionSize,
            Tone("#ffbf75", "#9a4705")));
        if (voxel.filtered_) {
            body.Children(Label("@filtered", kCaptionSize, kMuted));
        }
        body.Children(CandidateStats(state));
    } else if (state.mesh_busy_ && state.remesh_) {
        body.Children(Label("@sculptRunning", kBodySize, kMuted).Height(24));
    } else {
        body.Children(
            PropertyCell(
                "@voxelSpacing",
                Build::Column().Height(27).Width("58%").OnCreate<UI::ElementGroup>(
                    [send, tick = state.voxel_](UI::ElementGroup& host) {
                        auto field = std::make_shared<TransformField>(
                            "voxel-spacing", Translate("@voxelSpacing"));
                        host.AddChild(field);
                        field->BindStops(tick, kVoxelSizes, " mm", [send, tick](float value) {
                            send(Command::VOXEL, int(value) - tick);
                        });
                    })),
            ToggleCell("@fillCavities", state.voxel_solid_, Bind(send, Command::VOXEL_SOLID)),
            Build::Column().Gap(3).PaddingVertical(2).Children(
                Label("@gridAuto", kCaptionSize, kMuted).Attr("wrap", true).Height("auto"),
                Label("@gridRisk", kCaptionSize, kMuted).Attr("wrap", true).Height("auto")));
        if (state.mesh_error_) {
            const Key reason = !state.remesh_                                ? "@sculptFailed"
                               : voxel.error_ == Error::OPEN && voxel.solid_ ? "@fillLeaked"
                               : voxel.error_ == Error::OPEN                 ? "@voxelOpen"
                               : voxel.error_ == Error::BUDGET               ? "@voxelBudget"
                               : voxel.error_ == Error::CHANNELS             ? "@protectChannels"
                                                                             : "@voxelFailed";
            body.Children(Label(reason, kCaptionSize, Tone("#ffbf75", "#9a4705")).Attr("wrap", true).Height("auto"));
        }
        body.Children(Button("@voxelPreview", Bind(send, Command::REMESH), "grid3x3", kField)
                          .Enabled(state.CanEdit() && !state.mesh_busy_)
                          .Id("preview-remesh"));
    }
    return Section("@voxel", "box", std::move(body));
}

}
