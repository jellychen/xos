/**
 * @file framebuffer-surface.cc
 * @brief Portable presentation to framebuffers and embedded display callbacks.
 */

#include "framebuffer-surface.h"

namespace XOS::Picasso {

/**
 * @brief Stores a display buffer and optional synchronous submission function.
 * @param buffer Borrowed output pixels.
 * @param submit Optional driver callback.
 * @param context User data for the callback.
 */
FramebufferSurface::FramebufferSurface(PixelBuffer buffer, Submit submit, void* context) noexcept
    : buffer_(buffer), submit_(submit), context_(context) {
}

/**
 * @brief Reads the framebuffer's external dimensions.
 * @return Width and height in pixels.
 */
std::pair<int, int> FramebufferSurface::PixelSize() const {
    return {buffer_.width_, buffer_.height_};
}

/**
 * @brief Returns the framebuffer's fixed pixel encoding.
 * @return Configured output format.
 */
std::optional<PixelFormat> FramebufferSurface::OutputFormat() const noexcept {
    return buffer_.format_;
}

/**
 * @brief Returns the normalized stride, including any row padding.
 * @return Configured or derived row byte count.
 */
std::optional<std::size_t> FramebufferSurface::OutputRowBytes() const {
    return buffer_.RowBytes();
}

/**
 * @brief Returns metadata supplied by the display driver integration.
 * @return Physical subpixel layout.
 */
SubpixelOrder FramebufferSurface::DisplaySubpixelOrder() const noexcept {
    return buffer_.subpixel_order_;
}

/**
 * @brief Completes format conversion before notifying the display driver.
 * @param image Source frame.
 */
void FramebufferSurface::Present(const Image& image) {
    image.CopyTo(buffer_);
    if (submit_) {
        submit_(context_, buffer_);
    }
}

}
