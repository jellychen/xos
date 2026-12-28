/**
 * @file v.cc
 * @brief Group inspection and transform modules.
 */

#include "v.h"
#include "../mesh-remesh/v.h"
#include "../object-info/v.h"
#include "../button/v.h"
#include "../text-properties/v.h"
#include "app/sr3d/model/mesh-version.h"
#include "../diagnostics/v.h"
#include "../transform/v.h"
#include "../physics-settings/v.h"
#include "../scene-start/v.h"
#include "../primitive/v.h"
#include "../light-settings/v.h"
#include "../environment-settings/v.h"
#include "../reference-image/v.h"
#include "../surface-shading/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Group inspection and transform modules.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node ObjectProperties(const State& state, const Dispatch& send) {
    auto       panels = Build::Column().Gap(kPanelGap);
    const bool target = state.selected_objects_.contains(state.active_) &&
                        std::size_t(state.active_) < state.objects_.size();
    const bool single    = target && state.Single();
    const bool reference = single && state.objects_[state.active_].reference_;
    const bool inspect   = state.CanEdit() && !state.HasSurface();
    /*
     * Keep repair immediately after the transform or the editable generator.
     * Linked references and exact surfaces have their own inspectors.
     */
    const bool diagnostics = single && inspect && !reference;
#ifdef NXR_HAS_JOLT
    if (state.physics_pinned_) {
        AppendPhysicsSettings(panels, state, send);
    }
#endif
    if (state.LampSelected()) {
        panels.Children(LightSettings(state, send));
    } else if (state.objects_.empty()) {
        panels.Children(SceneStart(state, send));
    } else if (target) {
        /*
         * The scene can retain an active index after clearing the selection. Only
         * selected roots have a transform. A reference still has a placement.
         */
        panels.Children(
            Build::If(reference, [&] { return ReferenceInfo(state, send); }),
            Transform(state, send),
            Build::If(single && !reference && state.mode_ == Mode::OBJECT &&
                          !state.objects_[state.active_].generator_ && !state.object_remesh_ &&
                          !state.RepairActive(), [&] { return ObjectInfo(state, send); }),
            Build::If(single && !reference && state.objects_[state.active_].generator_.has_value(),
                      [&] { return PrimitivePanel(state.objects_[state.active_], send); }),
            Build::If(diagnostics, [&] { return Diagnostics(state, send); }),
            Build::If(state.CanRemeshObject(), [&] { return RemeshCell(state, send); }),
            Build::If(single && !reference && state.objects_[state.active_].version_ &&
                          state.objects_[state.active_].version_->text_, [&] {
                const auto& item = state.objects_[state.active_];
                return TextPanel(*item.version_->text_, send, item.locked_);
            }),
            Build::If((single && inspect && !reference && !state.HasSculptLevels()) ||
                (!single && state.CanShadeSelection() && std::ranges::all_of(state.selected_objects_,[&](int i){
                    const auto& mesh=state.objects_[i].version_;
                    return !mesh || (!mesh->surface_ && !mesh->levels_);
                })), [&] {
                return Button(single ? "@rigTitle" : "@rigShared", Bind(send, Command::RIG_OPEN), "bone", kPanel)
                    .Height(36).Id("rig-open").Enabled(state.ObjectReady());
            }),
            Build::If(single && state.HasSurface(), [&] {
                return Button("@cadEdit", Bind(send, Command::MODE, int(Mode::EDIT)), "edit-face", kPanel)
                    .Height(36).Id("surface-open").Enabled(state.CanEdit());
            }),
            Build::If(state.MeshSelection() && !state.HasSurface(), [&] { return ShadingCell(state, send); }));
    }
#ifdef NXR_HAS_JOLT
    // Keep the physics switches in reach, above variable-height generator and environment panels.
    if (!state.physics_pinned_) {
        AppendPhysicsSettings(panels, state, send);
    }
#endif
    return panels.Children(EnvironmentSettings(state, send));
}

}
