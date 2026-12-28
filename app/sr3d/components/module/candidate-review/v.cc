/**
 * @file v.cc
 * @brief Toggle the candidate and the original without changing history.
 */
#include "v.h"
#include "../base/mesh-count.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../button/v.h"
#include "app/sr3d/model/mesh-version.h"
#include "components/nerion/scene/geometry.h"

namespace XOS::Sr3d::Detail {
/**
 * @brief Avoid displaying an unchanged value twice, keeping the final column aligned.
 * @param state Current proposal and source.
 * @return Source and result metrics.
 */
Node CandidateStats(const State& state) {
    const auto& item    = state.objects_[state.active_];
    const auto& display = *state.preview_->display_;
    const auto  row     = [](Key key, size_t before, size_t after) {
        auto line = Row(6).Height(22).Children(Label(key, kCaptionSize, kMuted), Space());
        if (before != after) {
            line.Children(Label(MeshCount(before), kCaptionSize, kMuted),
                          Label("→", kCaptionSize, kMuted));
        }
        return line.Children(Label(MeshCount(after), kCaptionSize, before == after ? kText : kAccent));
    };
    // Unchanged vertices are already visible in the viewport readout.
    auto stats = Build::Column();
    if (!state.RepairActive() || item.vertices_ != display.Vertices().size()) {
        stats.Children(row("@vertices", item.vertices_, display.Vertices().size()));
    }
    stats.Children(row("@triangles", item.triangles_, display.Indices().size() / 3));
    if (state.RepairActive() && state.report_) {
        const auto& report = *state.report_;
        const auto metric = [&](Key key, std::size_t count, Key color) {
            if (count) {
                stats.Children(Row(7).Height(22).Children(
                    Build::Column().Width(7).Height(7).Radius(3.5f).Background(color),
                    Label(key, kCaptionSize, kMuted), Space(),
                    Label(MeshCount(count), kCaptionSize, kText)));
            }
        };
        metric("@sourceFaces", report.changed_, kText);
        metric("@addedFaces", report.inferred_faces_ ? report.inferred_faces_->size() : 0, kBlue);
    }
    return stats;
}

/**
 * @brief Preserve the existing sculpt remeshing actions.
 * @param send Window-local action publisher.
 * @return Discard and commit buttons.
 */
Node CandidateActions(const Dispatch& send) {
    return Row(6).Children(
        Button("@cancel", Bind(send, Command::AUDIT_CANCEL), "action-cancel", kField).Grow(1),
        Primary("@applyMesh", "check", Bind(send, Command::AUDIT_APPLY))
            .Grow(1)
            .Id("commit-candidate"));
}

}
