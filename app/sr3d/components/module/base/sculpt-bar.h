/**
 * @file sculpt-bar.h
 * @brief Keep the toolbar and inspector in agreement at every workspace width.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_SCULPT_BAR_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_SCULPT_BAR_H

#include "app/sr3d/model/sculpt-catalog.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {

/**
 * @brief Reserve room for localized labels before sizing the two brush fields.
 */
struct SculptBar {
private:

    /**
     * @brief Exclude fixed-strength paint presets and tools that write discrete attributes.
     * @param brush Stable catalog index.
     * @return Whether pressure can modulate this brush's strength.
     */
    [[nodiscard]] static bool SupportsPressure(int brush) noexcept {
        if (brush < 0 || brush >= static_cast<int>(kBrushes.size())) {
            return false;
        }
        const auto tool = kBrushes[brush];
        return tool != SculptTool::PAINT_HARD && tool != SculptTool::PAINT_SOFT &&
               tool != SculptTool::DENSITY && tool != SculptTool::FACE_SET_PAINT;
    }

public:

    /**
     * @brief Allocate each control group exactly once across both surfaces.
     * @param width Space left by document and mode actions, in logical points.
     * @param brush Stable brush identifier.
     * @param hasRecent Whether the document has a previous brush.
     */
    SculptBar(float width, int brush, bool hasRecent)
        : pressure_(width >= 420),
          strength_pressure_(SupportsPressure(brush)),
          axes_(width >= 518),
          tools_(width >= 686 || (width >= 450 && !axes_)),
          recent_(width >= 912 && hasRecent) {
        /*
         * Budget for field labels plus separators, then subtract each mounted
         * group before dividing the remaining row between the two sliders.
         */
        const float reserved = 154 + (pressure_ ? 58 : 0) + (axes_ ? 193 : 0) + (tools_ ? 124 : 0) +
                               (recent_ ? 213 : 0);
        track_ = std::clamp((width - reserved) / 2, 68.f, 154.f);
    }

    /**
     * @brief Header space for pressure switches and support for strength pressure.
     */
    bool pressure_;
    bool strength_pressure_;

    /**
     * @brief Presence of symmetry axes, quick actions and brush history in the header.
     */
    bool axes_;
    bool tools_;
    bool recent_;

    /**
     * @brief Shared slider width in logical pixels, including the numeric label.
     */
    float track_;
};

}

#endif
