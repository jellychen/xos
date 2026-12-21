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

/** @brief Borrow only EGL-compatible NV12 or P010 surfaces with known plane layouts. */
class DmaBufImporter final : public GlVideoImporter {
public:

    /** @brief Discover optional image import functions from the display's own driver. */
    DmaBufImporter(
        GrDirectContext&           context,
        sk_sp<const GrGLInterface> gl,
        const EglDriver&           driver,
        EGLDisplay                 display);

private:

    /** @brief Export each plane using its own file descriptor, offset, pitch and modifier. */
    std::shared_ptr<const void> Create(
        const std::shared_ptr<const AV::VideoSurface>& source,
        SkISize                                        size,
        void*                                          images[2]) override;

    PFNEGLCREATEIMAGEKHRPROC create_{};  ///< EGL_KHR_image_base constructor.
    bool modifiers_{};                   ///< Whether explicit DRM format modifiers are supported.
};

}  // namespace XOS::UI::Detail

#endif
