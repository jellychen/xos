/**
 * @file dma-buf-importer.h
 * @brief Imports DRM PRIME planes on the active X11 or Wayland EGL display.
 */

#ifndef XOS_UI_DMA_BUF_IMPORTER_H
#define XOS_UI_DMA_BUF_IMPORTER_H

#include "../egl-driver.h"
#include "../../video/gl-video-importer.h"
#include <EGL/eglext.h>

namespace XOS::UI::Detail {

/**
 * @brief Borrow only EGL-compatible NV12 or P010 surfaces with known plane layouts.
 */
class DmaBufImporter final : public GlVideoImporter {
public:

    /**
     * @brief Discover optional image import functions from the display's own driver.
     * @param context Context for the current operation.
     * @param gl OpenGL entry points for the active context.
     * @param driver Driver.
     * @param display Native display connection.
     */
    DmaBufImporter(
        GrDirectContext&           context,
        sk_sp<const GrGLInterface> gl,
        const EglDriver&           driver,
        EGLDisplay                 display);

private:

    /**
     * @brief Export each plane using its own file descriptor, offset, pitch and modifier.
     * @param source Source of the operation.
     * @param size Requested dimensions.
     * @param images Source images for rendering.
     * @return Shared owner for the imported resource, or null if import failed.
     */
    std::shared_ptr<const void> Create(
        const std::shared_ptr<const AV::VideoSurface>& source,
        SkISize                                        size,
        void*                                          images[2]) override;

    /**
     * @brief EGL_KHR_image_base constructor.
     */
    PFNEGLCREATEIMAGEKHRPROC create_{};

    /**
     * @brief Whether explicit DRM format modifiers are supported.
     */
    bool modifiers_{};
};

}  // namespace XOS::UI::Detail

#endif
