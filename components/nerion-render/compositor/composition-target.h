/**
 * @file composition-target.h
 * @brief Pairs a frame target slot with its location in the root view's coordinate system.
 */

#ifndef NXR_RENDER_COMPOSITOR_COMPOSITION_TARGET_H
#define NXR_RENDER_COMPOSITOR_COMPOSITION_TARGET_H

#include "../adapter/pixel-rect.h"
#include "../core/color.h"

#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Pairs a frame target slot with its location in the root view's coordinate system.
 */
struct CompositionTarget {
    /**
     * @brief Resource index assigned by the compositor.
     */
    unsigned index_;

    /**
     * @brief Root-relative screen region mapped to this target.
     */
    PixelRect region_;

    /**
     * @brief Borrow the target's pending clear until its first blend consumes it.
     * @details The pointer lives only through layout traversal. Offscreen paints omit it.
     */
    std::optional<Color>* pending_clear_{};
};

}  // namespace XOS::Nerion::Detail
#endif
