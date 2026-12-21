/**
 * @file angle-context.h
 * @brief Coordinates renderers sharing one physical GLES context.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_ANGLE_CONTEXT_H
#define NXR_RENDER_ADAPTER_GLES_ANGLE_CONTEXT_H

namespace XOS::Nerion {

class Isolated;

/**
 * @brief State handoff for the ANGLE/GLES backend on its submission thread.
 */
class AngleContext final {
public:

    /**
     * @brief Mark Nerion's GL state dirty after external GL commands on the same context.
     * @param renderer GLES renderer that will resume drawing.
     * @details Call after the external renderer finishes issuing commands and before Nerion's
     *          next draw. Repeated calls coalesce. Built-in SkiaViews perform their own handoff.
     * @throws std::logic_error On a different backend, thread, or during a View painter.
     */
    static void ResetContext(Isolated& renderer);
};

}

#endif
