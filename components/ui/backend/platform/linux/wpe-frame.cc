/**
 * @file wpe-frame.cc
 * @brief Copies browser buffers into stable scene images without reading back GPU pixels.
 */

#include "wpe-frame.h"

#if defined(NXR_UI_WPE)

#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>

#include <array>
#include <limits>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief DRM ARGB8888 value for the WebKit premultiplied compositor surface.
 */
constexpr guint32 kArgb8888 = 0x34325241u;

/**
 * @brief DRM XRGB8888 value for the WebKit opaque compositor surface.
 */
constexpr guint32 kXrgb8888 = 0x34325258u;

/**
 * @brief EGL sentinel modifier representing implicit DMA-BUF layout.
 */
constexpr guint64 kImplicitModifier = 0x00FFFFFFFFFFFFFFull;

/**
 * @brief Holds the producer's buffer while Ganesh samples the imported EGL image.
 */
struct SampledFrame {
    /**
     * @brief Retained view receiving the eventual release notification.
     */
    WPEView* view_;

    /**
     * @brief Retained exported browser buffer.
     */
    WPEBuffer* buffer_;
};

/**
 * @brief Release a DMA-BUF only after the queued GPU copy completes.
 * @param state Owned notification state from the Ganesh completion.
 */
void ReleaseSampledFrame(void* state) {
    auto* frame = static_cast<SampledFrame*>(state);
    wpe_view_buffer_released(frame->view_, frame->buffer_);
    g_object_unref(frame->buffer_);
    g_object_unref(frame->view_);
    delete frame;
}

/**
 * @brief Copy CPU-authored browser pixels into an immutable Skia image.
 * @param buffer Borrowed shared-memory frame.
 * @return Scene-owned image whose lifetime is independent of the browser's swapchain.
 */
sk_sp<SkImage> CopySharedMemory(WPEBufferSHM* buffer) {
    auto*      base = WPE_BUFFER(buffer);
    const auto info = SkImageInfo::Make(
        wpe_buffer_get_width(base),
        wpe_buffer_get_height(base),
        kBGRA_8888_SkColorType,
        kPremul_SkAlphaType);
    if (info.isEmpty() || wpe_buffer_shm_get_format(buffer) != WPE_PIXEL_FORMAT_ARGB8888) {
        return {};
    }
    auto* bytes = wpe_buffer_shm_get_data(buffer);
    if (!bytes) {
        return {};
    }
    gsize       size   = 0;
    const auto* pixels = g_bytes_get_data(bytes, &size);
    const auto  stride = wpe_buffer_shm_get_stride(buffer);
    const auto  length = info.computeByteSize(stride);
    if (!pixels || stride < info.minRowBytes() || length > size) {
        return {};
    }
    return SkImages::RasterFromData(info, SkData::MakeWithCopy(pixels, length), stride);
}

/**
 * @brief Import one packed RGBA buffer as an EGL image on the desktop renderer's connection.
 * @param display EGL display of the current window.
 * @param buffer Borrowed WPE DMA-BUF and plane metadata.
 * @return EGL image, or EGL_NO_IMAGE on an incompatible buffer.
 */
EGLImage ImportDmaBuf(EGLDisplay display, WPEBufferDMABuf* buffer) {
    const auto format = wpe_buffer_dma_buf_get_format(buffer);
    if ((format != kArgb8888 && format != kXrgb8888) ||
        wpe_buffer_dma_buf_get_n_planes(buffer) != 1) {
        return EGL_NO_IMAGE;
    }

    auto*                     base     = WPE_BUFFER(buffer);
    const auto                modifier = wpe_buffer_dma_buf_get_modifier(buffer);
    std::array<EGLAttrib, 17> attributes{
        EGL_WIDTH,
        wpe_buffer_get_width(base),
        EGL_HEIGHT,
        wpe_buffer_get_height(base),
        EGL_LINUX_DRM_FOURCC_EXT,
        format,
        EGL_DMA_BUF_PLANE0_FD_EXT,
        wpe_buffer_dma_buf_get_fd(buffer, 0),
        EGL_DMA_BUF_PLANE0_OFFSET_EXT,
        wpe_buffer_dma_buf_get_offset(buffer, 0),
        EGL_DMA_BUF_PLANE0_PITCH_EXT,
        wpe_buffer_dma_buf_get_stride(buffer, 0),
        EGL_NONE,
    };
    if (modifier != kImplicitModifier) {
        attributes[12] = EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT;
        attributes[13] = static_cast<guint32>(modifier);
        attributes[14] = EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT;
        attributes[15] = static_cast<guint32>(modifier >> 32);
        attributes[16] = EGL_NONE;
    }
    return eglCreateImage(
        display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, attributes.data());
}

/**
 * @brief Sample the imported GPU buffer into an image owned by this Skia context.
 * @param canvas Bound destination identifying the active Ganesh context.
 * @param view Borrowed WPE frame producer.
 * @param buffer Borrowed DMA-BUF frame.
 * @return Independent GPU image, or empty when import fails.
 */
sk_sp<SkImage> CopyDmaBuf(SkCanvas& canvas, WPEView* view, WPEBufferDMABuf* buffer) {
    auto*      gpu     = GrAsDirectContext(canvas.recordingContext());
    const auto display = eglGetCurrentDisplay();
    auto*      base    = WPE_BUFFER(buffer);
    const auto width   = wpe_buffer_get_width(base);
    const auto height  = wpe_buffer_get_height(base);
    const auto attach  = reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(
        eglGetProcAddress("glEGLImageTargetTexture2DOES"));
    if (!gpu || display == EGL_NO_DISPLAY || !attach || width <= 0 || height <= 0) {
        return {};
    }
    const auto target = SkSurfaces::RenderTarget(
        gpu, skgpu::Budgeted::kNo, SkImageInfo::MakeN32Premul(width, height));
    if (!target) {
        return {};
    }
    const auto handle = ImportDmaBuf(display, buffer);
    if (handle == EGL_NO_IMAGE) {
        return {};
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    attach(GL_TEXTURE_2D, handle);
    const auto error = glGetError();
    eglDestroyImage(display, handle);
    gpu->resetContext();
    if (!texture || error != GL_NO_ERROR) {
        glDeleteTextures(1, &texture);
        return {};
    }

    const auto backend = GrBackendTextures::MakeGL(
        width, height, skgpu::Mipmapped::kNo, {GL_TEXTURE_2D, texture, GL_RGBA8});
    const auto alpha  = wpe_buffer_dma_buf_get_format(buffer) == kXrgb8888 ? kOpaque_SkAlphaType
                                                                           : kPremul_SkAlphaType;
    auto       source = SkImages::AdoptTextureFrom(
        gpu, backend, kTopLeft_GrSurfaceOrigin, kRGBA_8888_SkColorType, alpha);
    if (!source) {
        return {};
    }
    auto* destination = target->getCanvas();
    destination->clear(SK_ColorTRANSPARENT);
    destination->drawImage(source, 0, 0);
    auto result = target->makeImageSnapshot();

    /*
     * The copy divorces the WebKit swapchain from retained tiles and display lists.
     */
    GrFlushInfo flush;
    flush.fFinishedProc = ReleaseSampledFrame;
    flush.fFinishedContext =
        new SampledFrame{WPE_VIEW(g_object_ref(view)), WPE_BUFFER(g_object_ref(base))};
    gpu->flush(target.get(), SkSurfaces::BackendSurfaceAccess::kNoAccess, flush);
    return result;
}

}

/**
 * @brief Import a single frame following the lifecycle of its memory source.
 * @param canvas Window canvas with the current renderer context bound.
 * @param view Borrowed browser-side WPE view.
 * @param buffer Borrowed WPE frame.
 * @return Image safe to retain in the scene.
 */
sk_sp<SkImage> ConsumeWpeFrame(SkCanvas& canvas, WPEView* view, WPEBuffer* buffer) {
    sk_sp<SkImage> image;
    if (WPE_IS_BUFFER_DMA_BUF(buffer)) {
        image = CopyDmaBuf(canvas, view, WPE_BUFFER_DMA_BUF(buffer));
    } else if (WPE_IS_BUFFER_SHM(buffer)) {
        image = CopySharedMemory(WPE_BUFFER_SHM(buffer));
    }
    wpe_view_buffer_rendered(view, buffer);
    if (!image || !WPE_IS_BUFFER_DMA_BUF(buffer)) {
        wpe_view_buffer_released(view, buffer);
    }
    return image;
}

}

#endif
