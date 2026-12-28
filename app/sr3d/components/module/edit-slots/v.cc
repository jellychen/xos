/**
 * @file v.cc
 * @brief Supply edit mode regions independently of window geometry.
 */

#include "v.h"
#include "../edit-header/v.h"
#include "../edit-properties/v.h"
#include "../button/v.h"
#include "../layout/v.h"
#include "app/sr3d/model/topology.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Bind the edit mode contributions to their named slots.
 * @param slots Named regions receiving controls for the active mode.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 */
void MountEdit(Slots& slots, const State& state, const Dispatch& send) {
    slots.header_     = EditHeader(state, send);
    slots.properties_ = EditProperties(state, send);
    if (state.Mirroring()) {
        slots.footer_ = Row(6).Children(
            Button("@cancel", Bind(send, Command::OPERATOR, 0), "close", kField)
                .Height(34)
                .PaddingHorizontal(8),
            Primary("@mirrorApply", "check",
                    Bind(send, Command::MESH_ACTION, static_cast<int>(MeshAction::MIRROR)))
                .Id("mirror-apply")
                .Enabled(!state.mesh_error_)
                .Grow(1)
                .Attr("flex-basis", 0));
        return;
    }
    /*
     * Keep both decisions outside the scrolling inspector. A released edge
     * profile is a draft, so leaving edit mode is not its confirm action.
     */
    if (state.ProfileActive()) {
        slots.footer_ = Row(6).Children(
            Button("@cancel", Bind(send, Command::MESH_HANDLE, 0), "close", kField)
                .Height(34)
                .PaddingHorizontal(8),
            Primary(state.handle_tool_ == MeshHandle::ROUND ? "@applyRound" : "@applyBevel",
                    "check", Bind(send, Command::MESH_ACCEPT))
                .Id("profile-apply")
                .Enabled(false)
                .Grow(1)
                .Attr("flex-basis", 0));
        return;
    }
    slots.footer_ =
        Primary(
            state.mesh_busy_ ? "@evaluating" : "@editDone", "check", Bind(send, Command::MODE, 0))
            .Enabled(!state.mesh_busy_);
}

}
