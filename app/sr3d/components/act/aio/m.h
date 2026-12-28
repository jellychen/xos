/**
 * @file m.h
 * @brief Separate document presentation from Aio layout.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_AIO_M_H
#define APP_SR3D_COMPONENTS_ACT_AIO_M_H

#include "../../module/base/state.h"
#include "app/sr3d/event/command.h"
#include "app/sr3d/event/selection.h"
#include <utility>
#include "app/sr3d/model/loader.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Single UI-thread owner of the current workspace snapshot.
 */
class AioModel {
public:

    /**
     * @brief Read the snapshot for a synchronous layout pass.
     * @return Reference valid while the model is alive.
     */
    [[nodiscard]] const State& Get() const noexcept {
        return state_;
    }

    /**
     * @brief Configure platform presentation preferences.
     * @param clientChrome Whether the title includes client frame buttons.
     * @param animate Whether the OS allows motion.
     */
    void Configure(bool clientChrome, bool animate);
    /**
     * @brief Apply a user intent without retaining the emitting control.
     * @param command Action selected by the user.
     * @param value Index or signed adjustment.
     */
    void Apply(Command command, int value);
    /**
     * @brief Replace or toggle an entire selection in one UI transaction.
     * @param selection Canvas hits in document order.
     * @return True when the selection changed.
     */
    bool Select(const ObjectSelection& selection);
    /**
     * @brief Keep the current scene interactive while a file is decoded.
     */
    void BeginImport();

    /**
     * @brief Restore a validated document snapshot while preserving worker state.
     * @param state Stable snapshot managed by this window.
     */
    void Restore(State state) {
        // A source without an outline (e.g. a legacy document) still needs one entry per leaf.
        if (state.scene_.rows_.size() < state.objects_.size() + state.lighting_.lamps_.size()) {
            state.scene_ =
                SceneOutline::Flat(int(state.objects_.size()), int(state.lighting_.lamps_.size()));
            state.scene_extra_.clear();
        }
        const bool importing = state_.importing_;
        state_               = std::move(state);
        state_.importing_    = importing;
    }

    /**
     * @brief Commit a new primitive and its measured mesh counts.
     * @param kind Index in the add menu.
     * @param data Triangulated mesh.
     */
    void Append(int kind, const ModelImport& data);
    /**
     * @brief Retain an accepted generator edit and update document counts.
     * @param parameters Validated primitive settings.
     * @param mesh Latest successful rebuild.
     */
    void Revise(const Primitive& parameters, const ModelImport& mesh);
    /**
     * @brief Switch document metadata only after geometry is available.
     * @param result Completed worker result.
     */
    void EndImport(const ModelImport& result);

private:

    /**
     * @brief Per-document settings preserved across mode changes.
     */
    State state_;
};

}

#endif
