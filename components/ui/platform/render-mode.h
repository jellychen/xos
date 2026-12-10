/**
 * @file render-mode.h
 * @brief Selects the Skia drawing backend for a desktop window.
 */

#ifndef NXR_UI_PLATFORM_RENDER_MODE_H
#define NXR_UI_PLATFORM_RENDER_MODE_H

namespace XOS::UI {

/**
 * @brief Rendering backend selected when the window is created.
 */
enum class RenderMode {
    /**
     * @brief Draw on a GPU-backed Skia surface.
     */
    GPU,
    /**
     * @brief Draw on a CPU-backed Skia surface.
     */
    CPU,

    /**
     * @brief Delegate the complete drawable to a producer scheduled only by native display ticks.
     */
    EXTERNAL,
};

}

#endif
