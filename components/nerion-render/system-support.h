/**
 * @file system-support.h
 * @brief Declares the rendering support query.
 */

#ifndef XOS_NERION_SYSTEM_SUPPORT_H
#define XOS_NERION_SYSTEM_SUPPORT_H

#include "adapter/backend/backend.h"
#include "platform/surface-kind.h"
#include "tracer/trace-support.h"

#include "common/types/system-support.h"

namespace XOS::Nerion {

/**
 * @brief Select an integration path for a device-free support query.
 */
enum class RenderUse {
    /**
     * @brief Renderer-owned device without a presentation surface.
     */
    HEADLESS,

    /**
     * @brief Render into an application texture on a borrowed queue or context.
     */
    HOST_TEXTURE,

    /**
     * @brief Present to a compatible native window supplied by the application.
     */
    NATIVE_WINDOW,

    /**
     * @brief Use the optional nerion_desktop shell and a transparent window.
     */
    DESKTOP_WINDOW,

    /**
     * @brief Embed a NerionView in a UI build with matching GPU texture interop.
     */
    UI_VIEW,

    /**
     * @brief Draw a SkiaView inside the renderer using the selected graphics API.
     */
    SKIA_VIEW,
};

/**
 * @brief Check whether this build has any usable real-time raster implementation.
 * @details The CPU scene graph and offline tracer have independent availability.
 * @return UNSUPPORTED if no native raster backend is compiled for this target.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

/**
 * @brief Query a packaged rendering path without opening a window or initializing a GPU.
 * @param backend Requested API, or AUTOMATIC to accept any matching backend.
 * @param use Integration path required by the caller.
 * @return SUPPORTED for a compiled path, otherwise UNSUPPORTED. Runtime driver checks remain
 *         with device creation and surface attachment.
 */
[[nodiscard]] XOS::SystemSupport GetRenderSupport(
    Backend   backend = Backend::AUTOMATIC,
    RenderUse use     = RenderUse::HEADLESS) noexcept;

/**
 * @brief Check a native window ABI before passing a borrowed pointer to the graphics driver.
 * @param kind Window or layer kind expected by the application.
 * @param backend Requested graphics API or AUTOMATIC for any compatible implementation.
 * @return UNSUPPORTED for foreign handles, unknown kinds or absent presentation adapters.
 */
[[nodiscard]] XOS::SystemSupport GetSurfaceSupport(
    SurfaceKind kind,
    Backend     backend = Backend::AUTOMATIC) noexcept;

}  // namespace XOS::Nerion

#endif  // XOS_NERION_SYSTEM_SUPPORT_H
