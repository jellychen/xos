/**
 * @file v.cc
 * @brief Supply sculpt mode regions independently of window geometry.
 */

#include "v.h"
#include "../sculpt-header/v.h"
#include "../brush-rail/v.h"
#include "../sculpt-properties/v.h"
#include "../voxel-settings/v.h"
#include "../candidate-review/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../section/v.h"
#include "../sculpt-matcap/v.h"
#include "../button/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Bind the sculpt mode contributions to their named slots.
 * @param slots Named regions receiving controls for the active mode.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 */
void MountSculpt(Slots& slots, const State& state, const Dispatch& send) {
    if (state.objects_[state.active_].generator_) {
        slots.tools_.reset();
        slots.header_     = Button("@returnToObject", Bind(send, Command::MODE, 0), "arrow-left");
        slots.properties_ = Build::Column().Gap(kPanelGap).Children(
            Section(
                "@convertMesh",
                "mesh",
                Build::Column().Gap(10).Children(
                    Label("@sculptConvertHint", kBodySize, kMuted)
                        .Attr("wrap", true)
                        .Height("auto"),
                    Primary("@convertSculpt", "brush", Bind(send, Command::CONVERT_MESH))
                        .Id("convert-sculpt")
                        .Enabled(state.CanEdit() && !state.mesh_busy_))),
            SculptMatcap(state, send));
        return;
    }
    slots.header_ = SculptHeader(state, send);
    if (state.preview_ || (state.mesh_busy_ && state.remesh_)) {
        slots.tools_.reset();
        slots.properties_ = VoxelSettings(state, send);
        slots.footer_ =
            state.preview_
                ? CandidateActions(send)
                : Button("@cancel", Bind(send, Command::AUDIT_CANCEL), "action-cancel", kField);
        return;
    }
    slots.tools_      = BrushRail(state, send);
    slots.properties_ = SculptProperties(state, send);
    const bool ready  = state.CanEdit() && !state.mesh_busy_;
    slots.footer_     = Row(6).Children(
        Button("@onlyFinish", Bind(send, Command::MODE, 0), "check", kField)
            .Id("finish-sculpt")
            .IconSize(15)
            .IconGap(4)
            .Height(34)
            .PaddingHorizontal(9)
            .Enabled(!state.mesh_busy_),
        Primary("@finishCheck", "scan", Bind(send, Command::INSPECT))
            .Id("finish-check")
            .IconSize(16)
            .IconGap(5)
            .PaddingHorizontal(6)
            .Grow(1)
            .Enabled(ready));
}

}
