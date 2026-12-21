/**
 * @file eagl-context.h
 * @brief Own the iOS GLES command stream and optional Core Animation drawable.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_IOS_EAGL_CONTEXT_H
#define NXR_RENDER_ADAPTER_GLES_IOS_EAGL_CONTEXT_H

#include "../gl.h"
#include "../../../../platform/surface.h"
#include "../../../../core/pixel-size.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Bind once per submission thread and share regular GLES textures between views.
 */
class EaglContext final {
public:

    /**
     * @brief Borrow the current ES3 context or create a private offscreen-capable context.
     */
    void Open(bool borrowed);

    /**
     * @brief Retire the drawable and release the owned context on the submission thread.
     */
    ~EaglContext();

    /**
     * @brief Check the host binding or restore the renderer-owned context.
     */
    [[nodiscard]] bool MakeCurrent() const noexcept;

    /**
     * @brief Test the physical context without changing the host's binding.
     */
    [[nodiscard]] bool IsCurrent() const noexcept;

    /**
     * @brief Retain a new CAEAGLLayer. Its storage is allocated on the first visible frame.
     */
    void Attach(const Surface& surface);

    /**
     * @brief Release drawable attachments while keeping scene resources and the context alive.
     */
    void Detach() noexcept;

    /**
     * @brief Allocate drawable storage at the requested physical size and reuse it across frames.
     * @return True when the native drawable and depth buffer are ready at that size.
     */
    [[nodiscard]] bool Prepare(PixelSize extent);

    /**
     * @brief Present the completed color renderbuffer through Core Animation.
     */
    [[nodiscard]] bool Present() noexcept;

    /**
     * @brief Return the layer's framebuffer for the final scene passes.
     */
    [[nodiscard]] GLuint Framebuffer() const noexcept {
        return framebuffer_;
    }

private:

    /**
     * @brief Retained native context, including when its binding is owned by the host.
     */
    std::shared_ptr<void> context_;

    /**
     * @brief Layer retained independently of any host-provided surface token.
     */
    std::shared_ptr<void> layer_;

    /**
     * @brief Last successfully allocated drawable extent in physical pixels.
     */
    PixelSize extent_{};

    /**
     * @brief Framebuffer used as the window target while encoding GLES passes.
     */
    GLuint framebuffer_{};

    /**
     * @brief Color renderbuffer allocated from the current Core Animation layer.
     */
    GLuint color_{};

    /**
     * @brief Depth storage matching the actual layer resolution.
     */
    GLuint depth_{};

    /**
     * @brief Forbid changing or clearing a host-owned context binding.
     */
    bool borrowed_{};
};

}

#endif
