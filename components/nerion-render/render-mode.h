/**
 * @file render-mode.h
 * @brief Select the integrator or the geometry inspection view.
 */

#ifndef NXR_NERION_RENDER_RENDER_MODE_H
#define NXR_NERION_RENDER_RENDER_MODE_H

namespace XOS::Nerion {

/**
 * @brief Select the work performed by the next viewport render.
 */
enum class RenderMode {
    /**
     * @brief Rasterize the published graph materials and scene lights.
     */
    REALTIME,

    /**
     * @brief Inspect deformed geometry under a view-local surface.
     */
    WORKBENCH,

#if !defined(NXR_RENDER_DISABLE_PATH_TRACING)
    /**
     * @brief Integrate the original materials with the path tracer.
     */
    PATH_TRACING
#endif
};

}  // namespace XOS::Nerion

#endif
