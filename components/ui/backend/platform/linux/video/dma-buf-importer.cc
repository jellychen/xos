/**
 * @file dma-buf-importer.cc
 * @brief Shares decoder surfaces through EGL_EXT_image_dma_buf_import.
 */

#include "dma-buf-importer.h"

#include <components/av/video/linux/dma-buf-plane.h>
#include <string>
#include <utility>

namespace XOS::UI::Detail {
using AV::Detail::DmaBufPlane;

/**
 * @brief Refuse import rather than mix object handles across EGL providers.
 * @param context Context for the current operation.
 * @param gl OpenGL entry points for the active context.
 * @param driver Driver.
 * @param display Native display connection.
 */
DmaBufImporter::DmaBufImporter(
    GrDirectContext&           context,
    sk_sp<const GrGLInterface> gl,
    const EglDriver&           driver,
    EGLDisplay                 display)
    : GlVideoImporter(context, std::move(gl)) {
    const auto*       text       = driver.Extensions(display);
    const std::string extensions = std::string(" ") + (text ? text : "") + " ";
    if (extensions.find(" EGL_EXT_image_dma_buf_import ") == std::string::npos) {
        return;
    }
    modifiers_ = extensions.find(" EGL_EXT_image_dma_buf_import_modifiers ") != std::string::npos;
    display_   = display;
    create_ =
        reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(driver.get_proc_address_("eglCreateImageKHR"));
    destroy_ = reinterpret_cast<DestroyImage>(driver.get_proc_address_("eglDestroyImageKHR"));
    bind_ = reinterpret_cast<BindImage>(driver.get_proc_address_("glEGLImageTargetTexture2DOES"));
}

/**
 * @brief Import composed or split NV12 and P010 without reinterpreting their component sizes.
 * @param source Source of the operation.
 * @param size Requested dimensions.
 * @param images Source images for rendering.
 * @return Shared owner for the imported resource, or null if import failed.
 */
std::shared_ptr<const void> DmaBufImporter::Create(
    const std::shared_ptr<const AV::VideoSurface>& source,
    SkISize                                        size,
    void*                                          images[2]) {
    if (!create_ || source->storage_ != AV::VideoSurface::Storage::DRM_PRIME ||
        !source->native_handle_) {
        return {};
    }
    for (int i = 0; i < 2; ++i) {
        DmaBufPlane plane;
        const int   width  = i ? size.width() / 2 + size.width() % 2 : size.width();
        const int   height = i ? size.height() / 2 + size.height() % 2 : size.height();
        const bool  wide   = source->format_ == AV::VideoSurface::Format::P010;
        if (!plane.Read(source->native_handle_, i, width, height, wide)) {
            return {};
        }
        const auto modifier = plane.modifier_;
        if (!modifiers_ && modifier != 0 && modifier != DmaBufPlane::kInvalidModifier) {
            return {};
        }
        EGLint attrs[] = {
            EGL_WIDTH,
            width,
            EGL_HEIGHT,
            height,
            EGL_LINUX_DRM_FOURCC_EXT,
            static_cast<EGLint>(plane.format_),
            EGL_DMA_BUF_PLANE0_FD_EXT,
            plane.fd_,
            EGL_DMA_BUF_PLANE0_OFFSET_EXT,
            plane.offset_,
            EGL_DMA_BUF_PLANE0_PITCH_EXT,
            plane.pitch_,
            EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT,
            static_cast<EGLint>(modifier),
            EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT,
            static_cast<EGLint>(modifier >> 32),
            EGL_NONE};
        if (!modifiers_ || modifier == DmaBufPlane::kInvalidModifier) {
            attrs[12] = EGL_NONE;
        }
        images[i] = create_(display_, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, attrs);
        if (!images[i]) {
            return {};
        }
    }
    return source;
}

}  // namespace XOS::UI::Detail
