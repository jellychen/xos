/**
 * @file m.h
 * @brief Keep a document's assistant placement independent of scene history.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_ASSISTANT_M_H
#define APP_SR3D_COMPONENTS_MODULE_ASSISTANT_M_H

#include "app/sr3d/ai/presentation.h"
#include "include/core/SkRect.h"

#include <optional>

namespace XOS::Sr3d::Detail {

/**
 * @brief Treat collapse and dismissal as temporary changes of visibility.
 */
class AssistantModel final {
public:

    /**
     * @brief Mutually exclusive placements within one document.
     */
    enum class Mode {
        /**
         * @brief Reserve an extra column after the inspector.
         */
        DOCKED,

        /**
         * @brief Constrain a movable panel to the viewport.
         */
        FLOATING,

        /**
         * @brief Release the column but retain a compact launcher.
         */
        COLLAPSED
    };

    /**
     * @brief Apply a presentation request while retaining the last expanded placement.
     * @param action Requested change of placement or visibility.
     */
    void Change(AssistantAction action) noexcept;

    /**
     * @brief Compute additional space required after the inspector.
     * @param width Available client width in logical points.
     * @return Width including the gutter, zero outside the dock.
     */
    [[nodiscard]] float Reserved(float width) const noexcept;

    /**
     * @brief Fit the panel or launcher into its available area.
     * @param size Native client dimensions in logical points.
     * @param canvas Visible viewport in client coordinates.
     * @return Client rectangle in logical points, empty when hidden.
     */
    [[nodiscard]] SkRect Bounds(SkSize size, SkRect canvas) const noexcept;

    /**
     * @brief Save the preferred floating position for future layouts.
     * @param origin Preferred top-left point in client coordinates.
     */
    void Move(SkPoint origin) noexcept {
        origin_ = origin;
    }

    /**
     * @brief Check visibility including the compact launcher.
     * @return True for any visible placement.
     */
    [[nodiscard]] bool Open() const noexcept {
        return open_;
    }

    /**
     * @brief Read the current presentation mode.
     * @return Mode used by the next layout pass.
     */
    [[nodiscard]] Mode Placement() const noexcept {
        return mode_;
    }

private:

    /**
     * @brief Whether either the assistant or its launcher is visible.
     */
    bool open_ = false;

    /**
     * @brief Placement used for the current layout pass.
     */
    Mode mode_ = Mode::DOCKED;

    /**
     * @brief Last expanded placement to restore after minimizing.
     */
    Mode restore_ = Mode::DOCKED;

    /**
     * @brief Preferred floating position in client points, unset before the first drag.
     */
    std::optional<SkPoint> origin_;
};

}

#endif
