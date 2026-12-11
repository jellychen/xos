/**
 * @file framebuffer-surface.h
 * @brief Portable display submission for systems exposing a framebuffer or panel callback.
 */

#ifndef XOS_PICASSO_CORE_FRAMEBUFFER_SURFACE_H
#define XOS_PICASSO_CORE_FRAMEBUFFER_SURFACE_H

#include "window-surface.h"

namespace XOS::Picasso {

/**
 * @brief Copies frames into caller-owned storage and optionally submits them to a display.
 * @details The storage and callback context must outlive the adapter. A driver with
 * asynchronous DMA must finish consuming the buffer before the callback returns.
 */
class FramebufferSurface final : public WindowSurface {
public:

    /**
     * @brief Receives the configured pixel buffer after each flush.
     */
    using Submit = void (*)(void* context, const PixelBuffer& buffer);

    /**
     * @brief Creates a portable display target.
     * @param buffer Borrowed output pixels and their format.
     * @param submit Optional synchronous driver callback.
     * @param context Optional callback context.
     */
    explicit FramebufferSurface(
        PixelBuffer buffer,
        Submit      submit  = nullptr,
        void*       context = nullptr) noexcept;

    /**
     * @brief Reads configured output dimensions.
     * @return Width and height in pixels.
     */
    [[nodiscard]] std::pair<int, int> PixelSize() const override;

    /**
     * @brief Reports the configured framebuffer output encoding.
     * @return Pixel format used by the framebuffer.
     */
    [[nodiscard]] std::optional<PixelFormat> OutputFormat() const noexcept override;

    /**
     * @brief Reads the validated framebuffer row stride.
     * @return Byte distance between successive rows.
     */
    [[nodiscard]] std::optional<std::size_t> OutputRowBytes() const override;

    /**
     * @brief Reports the subpixel layout supplied by the display host.
     * @return Configured display subpixel layout.
     */
    [[nodiscard]] SubpixelOrder DisplaySubpixelOrder() const noexcept override;

    /**
     * @brief Converts a frame into the configured layout and notifies the host.
     * @param image Native frame of the same extent.
     */
    void Present(const Image& image) override;

private:

    /**
     * @brief Borrowed frame storage with its designated pixel layout.
     */
    PixelBuffer buffer_;

    /**
     * @brief Optional synchronous callback invoked after conversion.
     */
    Submit submit_;

    /**
     * @brief Opaque data passed to the presentation callback.
     */
    void* context_;
};

}

#endif
