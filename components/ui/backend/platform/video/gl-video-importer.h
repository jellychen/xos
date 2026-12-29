/**
 * @file gl-video-importer.h
 * @brief Binds EGL images on the exact GLES context used for window composition.
 */

#ifndef XOS_UI_GL_VIDEO_IMPORTER_H
#define XOS_UI_GL_VIDEO_IMPORTER_H

#include "../../../renderer/video/video-importer.h"

#include "include/gpu/ganesh/gl/GrGLInterface.h"

namespace XOS::UI::Detail {

/**
 * @brief Shares two EGL images with Ganesh while keeping the producer alive through GPU use.
 */
class GlVideoImporter : public VideoImporter {
public:

    /**
     * @brief Bind the GL dispatch belonging to this window and its EGL provider.
     * @param context Context for the current operation.
     * @param gl OpenGL entry points for the active context.
     */
    GlVideoImporter(GrDirectContext& context, sk_sp<const GrGLInterface> gl);

    /**
     * @brief Wrap the two native planes or return null for the CPU plane fallback.
     * @param surface Native or rendering surface.
     * @param info Metadata for the current operation.
     * @return Imported image, or null when this path cannot handle the frame.
     */
    sk_sp<SkImage> Import(
        const std::shared_ptr<const AV::VideoSurface>& surface,
        const SkYUVAInfo&                              info) override;

    /**
     * @brief Release completed entries without waiting for unfinished GPU work.
     */
    void Collect() noexcept;

    /**
     * @brief Check the extension dispatch and GPU completion primitives before requesting sharing.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] bool Available() const noexcept override;

    /**
     * @brief Retire pending decoder references before destroying a still-current GL context.
     */
    void Drain() noexcept;

protected:

    using BindImage    = void(GR_GL_FUNCTION_TYPE*)(GrGLenum, void*);
    using DestroyImage = unsigned(GR_GL_FUNCTION_TYPE*)(void*, void*);

    /**
     * @brief Borrowed EGL display.
     */
    void* display_{};

    /**
     * @brief GL_OES_EGL_image entry point.
     */
    BindImage bind_{};

    /**
     * @brief EGL_KHR_image_base release entry point.
     */
    DestroyImage destroy_{};

    /**
     * @brief Device's actual EGL dispatch.
     */
    sk_sp<const GrGLInterface> gl_;

    /**
     * @brief Require a complete and healthy synchronization API for this context.
     * @return True if GL can signal and reclaim every outstanding video texture.
     */
    [[nodiscard]] bool CanSynchronize() const noexcept;

    /**
     * @brief Pin a single imported GL texture until both Ganesh and its commands retire.
     * @param name Name used for lookup.
     * @param size Requested dimensions.
     * @return Image referencing the RGBA plane, or null if wrapping failed.
     */
    sk_sp<SkImage> WrapRgba(GrGLuint name, SkISize size);

    /**
     * @brief Create two temporary EGL views and return a lease on the storage they reference.
     * @param source Source of the operation.
     * @param size Requested dimensions.
     * @param images Source images for rendering.
     * @return Shared owner for the imported resource, or null if import failed.
     */
    virtual std::shared_ptr<const void> Create(
        const std::shared_ptr<const AV::VideoSurface>& source,
        SkISize                                        size,
        void*                                          images[2]) = 0;

private:

    struct Slot;

    /**
     * @brief Keep failed fences pinned until the renderer drains the queue.
     */
    bool sync_failed_{};

    /**
     * @brief Bound the number of pinned decoder pictures.
     */
    std::array<std::shared_ptr<Slot>, 8> slots_;
};

}  // namespace XOS::UI::Detail

#endif
