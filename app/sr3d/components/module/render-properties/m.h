/**
 * @file m.h
 * @brief Keep each render inspector at its last reading position within a document.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_RENDER_PROPERTIES_M_H
#define APP_SR3D_COMPONENTS_MODULE_RENDER_PROPERTIES_M_H

#include "../base/state.h"

#include <array>
#include <cstddef>

namespace XOS::Sr3d::Detail {

/** @brief Distinct control lists sharing the same native scroll view. */
enum class RenderPane {
    SELECTION,
    MATERIAL,
    LIGHT,
    ENVIRONMENT,
    CAMERA,
    NORMAL,
    HIGH,
    TRACE,
    COUNT
};

/**
 * @brief Use the same routing for content, transitions and scroll restoration.
 * @param state Render workspace snapshot.
 * @return Identity of the control list about to be mounted.
 */
[[nodiscard]] inline RenderPane CurrentRenderPane(const State& state) {
    if (state.tab_ == 2) {
        return state.tier_ == RenderTier::TRACE  ? RenderPane::TRACE
               : state.tier_ == RenderTier::HIGH ? RenderPane::HIGH
                                                 : RenderPane::NORMAL;
    }
    if (state.LampSelected()) {
        return RenderPane::LIGHT;
    }
    if (state.tab_ == 1) {
        return RenderPane::ENVIRONMENT;
    }
    if (state.tab_ == 3) {
        return RenderPane::CAMERA;
    }
    return state.CanFinish() ? RenderPane::MATERIAL : RenderPane::SELECTION;
}

/** @brief Retain only logical offsets, never controls, meshes or document snapshots. */
class RenderScroll final {
public:
    /**
     * @brief Save the outgoing position before the inspector is replaced.
     * @param state Incoming render workspace.
     * @param offset Offset of the currently mounted list in logical points.
     * @return Preferred offset, clamped after layout by the scroll view.
     */
    [[nodiscard]] float Activate(const State& state, float offset) noexcept {
        if (current_ != RenderPane::COUNT) {
            offsets_[static_cast<std::size_t>(current_)] = offset;
        }
        current_ = CurrentRenderPane(state);
        return offsets_[static_cast<std::size_t>(current_)];
    }

private:
    std::array<float, static_cast<std::size_t>(RenderPane::COUNT)> offsets_{};
    RenderPane current_ = RenderPane::COUNT;
};

}

#endif
