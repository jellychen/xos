/**
 * @file gl-video-importer.h
 * @brief Binds EGL images on the exact GLES context used for window composition.
 */

#ifndef XOS_UI_GL_VIDEO_IMPORTER_H
#define XOS_UI_GL_VIDEO_IMPORTER_H

#include "../../../renderer/video/video-importer.h"

#include "include/gpu/ganesh/gl/GrGLInterface.h"

namespace XOS::UI::Detail {

/** @brief Shares two EGL images with Ganesh while keeping the producer alive through GPU use. */
class GlVideoImporter : public VideoImporter {
public:

    /** @brief Bind the GL dispatch belonging to this window and its EGL provider. */
    GlVideoImporter(GrDirectContext& context, sk_sp<const GrGLInterface> gl);

    /** @brief Wrap the two native planes or return null for the CPU plane fallback. */
    sk_sp<SkImage> Import(
        const std::shared_ptr<const AV::VideoSurface>& surface,
        const SkYUVAInfo&                              info) override;

    /** @brief Release completed entries without waiting for unfinished GPU work. */
    void Collect() noexcept;

    /** @brief Check the extension dispatch and GPU completion primitives before requesting sharing.
     */
    [[nodiscard]] bool Available() const noexcept override;

    /** @brief Retire pending decoder references before destroying a still-current GL context. */
    void Drain() noexcept;

protected:

    using BindImage    = void(GR_GL_FUNCTION_TYPE*)(GrGLenum, void*);
    using DestroyImage = unsigned(GR_GL_FUNCTION_TYPE*)(void*, void*);
    void*                      display_{};  ///< Borrowed EGL display.
    BindImage                  bind_{};     ///< GL_OES_EGL_image entry point.
    DestroyImage               destroy_{};  ///< EGL_KHR_image_base release entry point.
    sk_sp<const GrGLInterface> gl_;         ///< Device's actual EGL dispatch.

    /**
     * @brief Require a complete and healthy synchronization API for this context.
     * @return True if GL can signal and reclaim every outstanding video texture.
     */
    [[nodiscard]] bool CanSynchronize() const noexcept;

    /** @brief Pin a single imported GL texture until both Ganesh and its commands retire. */
    sk_sp<SkImage> WrapRgba(GrGLuint name, SkISize size);

    /** @brief Create two temporary EGL views and return a lease on the storage they reference. */
    virtual std::shared_ptr<const void> Create(
        const std::shared_ptr<const AV::VideoSurface>& source,
        SkISize                                        size,
        void*                                          images[2]) = 0;

private:

    struct Slot;
    bool sync_failed_{};  ///< Keep failed fences pinned until the renderer drains the queue.
    std::array<std::shared_ptr<Slot>, 8> slots_;  ///< Bound the number of pinned decoder pictures.
};

}  // namespace XOS::UI::Detail

#endif
