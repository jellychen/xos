/**
 * @file v.cc
 * @brief Display an independent subdivision modifier in the inspector.
 */
#include "v.h"
#include "../section/v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../icon/v.h"
#include "../button/v.h"
#include "app/sr3d/model/topology.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Pick the preview depth without modifying the source control mesh.
 * @param state Active object and display version.
 * @param send Window-local event publisher.
 * @return Subdivision level control and explicit application action.
 */
Node EditSubdivision(const State& state, const Dispatch& send) {
    const auto& version = state.objects_[state.active_].version_;
    const auto  current = state.Mirroring() ? state.mirror_level_ : version ? version->level_ : 0;
    const auto  corners =
        version && version->cage_ ? version->cage_->corners_.size() : state.source_corners_;
    auto levels = Row(2).Padding(3).Radius(7).Background(Tone("#19191b", "#eef0f3"));
    for (int i = 0; i <= kMaxPreviewLevel; ++i) {
        const bool fits   = FitsSubdivision(corners, i);
        const auto prefix = fits ? "cc-level-" : "cc-level-limit-";
        levels.Children(LevelButton(i, Bind(send, Command::MESH_LEVEL, i), current == i)
                            .Id(current == i ? "cc-level" : prefix + std::to_string(i))
                            .Enabled(!state.mesh_busy_ && fits));
    }
    auto body = Build::Column().Gap(7).Children(std::move(levels));
    if (state.CanInspectSubdivision()) {
        body.Children(
            Label("@ccRejected", kCaptionSize, Tone("#ffbd72", "#9a4705"))
                .Attr("wrap", true)
                .Height("auto"),
            Button("@runScan", Bind(send, Command::INSPECT), "scan", kBlue)
                .Id("cc-inspect")
                .Height(28)
                .IconSize(14));
    }
    if (current || !state.CanInspectSubdivision()) {
        body.Children(
            Button(
                "@ccApply",
                Bind(send, Command::MESH_ACTION, static_cast<int>(MeshAction::APPLY)),
                "check",
                current ? kBlue : kField)
                .Height(28)
                .IconSize(14)
                .Enabled(current > 0 && !state.mesh_busy_ && !state.Mirroring()));
    }
    return Section(
               "@liveCC",
               "edit-subdivide",
               std::move(body),
               Label(
                   current > kMaxPreviewLevel ? "Catmull–Clark  " + std::to_string(current)
                                              : "Catmull–Clark",
                   kCaptionSize,
                   current ? kAccent : kMuted))
        .Id("edit-subdivision");
}
}
