/**
 * @file preview-peek.h
 * @brief Track one temporary source comparison per document window.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_PREVIEW_PEEK_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_PREVIEW_PEEK_H

#include "state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Restore only the preview temporarily displaced by a Space gesture.
 */
class PreviewPeek {
public:

    /**
     * @brief Share the shortcut predicate with the status bar.
     * @param state Current window snapshot.
     * @return Whether the workspace has a comparable candidate.
     */
    [[nodiscard]] static bool Available(const State& state) noexcept {
        return state.preview_ && (state.mode_ == Mode::SCULPT || state.RepairActive());
    }

    /**
     * @brief Claim the first press without retaining a potentially large mesh.
     * @param state Snapshot before dispatching the comparison.
     * @return True when the controller should show the original.
     */
    [[nodiscard]] bool Begin(const State& state) noexcept {
        if (!Available(state) || state.preview_original_ || !candidate_.expired()) {
            return false;
        }
        candidate_ = state.preview_;
        return true;
    }

    /**
     * @brief Release the gesture on key up or focus loss.
     * @param state Snapshot at release.
     * @return True only when the same candidate must be restored.
     */
    [[nodiscard]] bool End(const State& state) noexcept {
        const bool restore =
            Available(state) && state.preview_original_ && candidate_.lock() == state.preview_;
        candidate_.reset();
        return restore;
    }

private:

    std::weak_ptr<const MeshVersion> candidate_;
};

}

#endif
