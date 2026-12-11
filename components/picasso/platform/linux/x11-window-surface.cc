/**
 * @file x11-window-surface.cc
 * @brief Copies a CPU image into the visuals supported by native X11 windows.
 */

#include "x11-window-surface.h"
#include "../../core/failure.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <bit>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>

namespace XOS::Picasso {

namespace {

/**
 * @brief Gets current drawable dimensions and visual information from X11.
 * @param display Borrowed display connection.
 * @param window Window to query.
 * @return Current X11 window attributes.
 */
XWindowAttributes Attributes(void* display, unsigned long window) {
    XWindowAttributes attributes{};
    if (!XGetWindowAttributes(static_cast<Display*>(display), window, &attributes)) {
        Detail::Fail<std::runtime_error>("Picasso could not query the X11 window");
    }
    return attributes;
}

/**
 * @brief Releases an XImage and its allocated storage.
 * @param frame Owned XImage.
 */
void DestroyFrame(XImage* frame) noexcept {
    XDestroyImage(frame);
}

/**
 * @brief Scales an eight-bit channel into the mask of a TrueColor visual.
 * @param byte Premultiplied color channel.
 * @param mask Target visual's channel field.
 * @return Scaled field in native X11 pixel representation.
 */
unsigned long VisualChannel(unsigned byte, unsigned long mask) noexcept {
    const int  shift   = std::countr_zero(mask);
    const auto maximum = mask >> shift;
    const auto value   = ((static_cast<std::uint64_t>(byte) * maximum + 127) / 255) << shift;
    return static_cast<unsigned long>(value) & mask;
}

}

/**
 * @brief Borrows the supplied X11 connection and window.
 * @param display Pointer returned by XOpenDisplay or the GUI toolkit.
 * @param window Existing drawable ID.
 */
X11WindowSurface::X11WindowSurface(void* display, unsigned long window)
    : display_(display), window_(window) {
    if (display_ == nullptr || window_ == 0) {
        Detail::Fail<std::invalid_argument>("Picasso requires an X11 display and window");
    }
}

/**
 * @brief Reads current dimensions from the X server.
 * @return Width and height in device pixels.
 */
std::pair<int, int> X11WindowSurface::PixelSize() const {
    const auto attributes = Attributes(display_, window_);
    return {attributes.width, attributes.height};
}

/**
 * @brief Sends the image using normal X11 ZPixmap transport.
 * @param image CPU frame in native premultiplied format.
 */
void X11WindowSurface::Present(const Image& image) {
    if (image.Pixels().empty()) {
        return;
    }
    const auto attributes = Attributes(display_, window_);
    if (attributes.width != image.Width() || attributes.height != image.Height() ||
        attributes.visual->c_class != TrueColor) {
        Detail::Fail<std::invalid_argument>(
            "Picasso X11 image requires a matching TrueColor window");
    }

    auto*      display = static_cast<Display*>(display_);
    const auto width   = static_cast<unsigned>(image.Width());
    const auto height  = static_cast<unsigned>(image.Height());
    const std::unique_ptr<XImage, decltype(&DestroyFrame)> frame(
        XCreateImage(
            display,
            attributes.visual,
            static_cast<unsigned>(attributes.depth),
            ZPixmap,
            0,
            nullptr,
            width,
            height,
            32,
            0),
        DestroyFrame);
    if (!frame) {
        Detail::Fail<std::bad_alloc>("Picasso allocation failed");
    }
    if (frame->bytes_per_line <= 0 ||
        height > std::numeric_limits<std::size_t>::max() /
                     static_cast<std::size_t>(frame->bytes_per_line) ||
        !frame->red_mask || !frame->green_mask || !frame->blue_mask) {
        Detail::Fail<std::runtime_error>("Picasso X11 image layout is invalid");
    }
    const auto stride = static_cast<std::size_t>(frame->bytes_per_line);
    frame->data       = static_cast<char*>(std::calloc(height, stride));
    if (frame->data == nullptr) {
        Detail::Fail<std::bad_alloc>("Picasso allocation failed");
    }

    /*
     * A native 32-bit visual can receive whole rows directly. General TrueColor
     * layouts use XPutPixel to honor byte order, visual depth, and pixel packing.
     */
    constexpr int kNativeOrder = std::endian::native == std::endian::little ? LSBFirst : MSBFirst;
    const auto    pixels       = image.Pixels();
    if (frame->bits_per_pixel == 32 && frame->byte_order == kNativeOrder &&
        frame->red_mask == 0x00ff0000 && frame->green_mask == 0x0000ff00 &&
        frame->blue_mask == 0x000000ff && stride >= width * sizeof(std::uint32_t)) {
        for (unsigned y = 0; y < height; ++y) {
            std::memcpy(
                frame->data + y * stride,
                pixels.data() + y * std::size_t(width),
                width * sizeof(std::uint32_t));
        }
    } else {
        for (unsigned y = 0; y < height; ++y) {
            for (unsigned x = 0; x < width; ++x) {
                const auto          pixel  = pixels[y * std::size_t(width) + x];
                const unsigned long native = VisualChannel((pixel >> 16) & 255, frame->red_mask) |
                                             VisualChannel((pixel >> 8) & 255, frame->green_mask) |
                                             VisualChannel(pixel & 255, frame->blue_mask);
                XPutPixel(frame.get(), static_cast<int>(x), static_cast<int>(y), native);
            }
        }
    }

    const GC gc = XCreateGC(display, window_, 0, nullptr);
    if (!gc) {
        Detail::Fail<std::runtime_error>("Picasso could not create an X11 graphics context");
    }
    XPutImage(display, window_, gc, frame.get(), 0, 0, 0, 0, width, height);
    XFreeGC(display, gc);
    XFlush(display);
}

}
