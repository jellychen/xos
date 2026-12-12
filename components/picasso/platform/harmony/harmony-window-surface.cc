/**
 * @file harmony-window-surface.cc
 * @brief Maps and submits CPU-write buffers from a HarmonyOS native window queue.
 */

#include "harmony-window-surface.h"
#include "../../core/failure.h"

#include <native_buffer/native_buffer.h>
#include <native_window/external_window.h>

#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <stdexcept>

namespace XOS::Picasso {

namespace {

/**
 * @brief Tracks ownership of a requested buffer, its fence, and its CPU mapping.
 */
struct Frame {
    /**
     * @brief Window queue that owns the requested native buffer.
     */
    OHNativeWindow* window_;

    /**
     * @brief Unsubmitted buffer handle, aborted during cleanup if still held.
     */
    OHNativeWindowBuffer* buffer_ = nullptr;

    /**
     * @brief Owned release fence descriptor, or negative when no fence is active.
     */
    int fence_ = -1;

    /**
     * @brief CPU address of the buffer mapping, or MAP_FAILED before mapping.
     */
    void* mapping_ = MAP_FAILED;

    /**
     * @brief Mapped length used to unmap the buffer.
     */
    std::size_t bytes_ = 0;

    /**
     * @brief Releases the fence, mapping and any uncommitted queue buffer.
     */
    ~Frame() {
        if (fence_ >= 0) {
            close(fence_);
        }
        if (mapping_ != MAP_FAILED) {
            munmap(mapping_, bytes_);
        }
        if (buffer_) {
            OH_NativeWindow_NativeWindowAbortBuffer(window_, buffer_);
        }
    }
};

/**
 * @brief Waits for the consumer's fence before the CPU writes the queue buffer.
 * @param fd Borrowed fence descriptor or -1 when no wait is necessary.
 */
void WaitForFence(int fd) {
    if (fd < 0) {
        return;
    }
    pollfd ready{fd, POLLIN, 0};
    int    result;
    do {
        result = poll(&ready, 1, -1);
    } while (result < 0 && errno == EINTR);
    if (result <= 0 || (ready.revents & POLLIN) == 0 ||
        (ready.revents & (POLLERR | POLLNVAL)) != 0) {
        Detail::Fail<std::runtime_error>("Picasso could not wait for the HarmonyOS release fence");
    }
}

/**
 * @brief Maps packed HarmonyOS buffer layouts to Picasso pixel encodings.
 * @param format Native buffer format.
 * @return Equivalent external pixel format.
 */
PixelFormat DecodeFormat(int format) {
    switch (format) {
    case NATIVEBUFFER_PIXEL_FMT_RGBA_8888: return PixelFormat::RGBA8888_PREMULTIPLIED;
    case NATIVEBUFFER_PIXEL_FMT_BGRA_8888: return PixelFormat::BGRA8888_PREMULTIPLIED;
    case NATIVEBUFFER_PIXEL_FMT_RGBX_8888: return PixelFormat::RGBX8888;
    case NATIVEBUFFER_PIXEL_FMT_RGB_565:   return PixelFormat::RGB565;
    case NATIVEBUFFER_PIXEL_FMT_RGB_888:   return PixelFormat::RGB888;
    }
    Detail::Fail<std::invalid_argument>("Picasso HarmonyOS native buffer format is unsupported");
}

}

/**
 * @brief Borrows an existing native window and validates the caller-supplied extent.
 * @param window Borrowed configured native window.
 * @param width Device-pixel width.
 * @param height Device-pixel height.
 */
HarmonyWindowSurface::HarmonyWindowSurface(void* window, int width, int height) : window_(window) {
    if (window_ == nullptr) {
        Detail::Fail<std::invalid_argument>("Picasso requires a HarmonyOS native window");
    }
    Resize(width, height);
}

/**
 * @brief Records the new extent after the host configures the native window.
 * @param width New device-pixel width.
 * @param height New device-pixel height.
 */
void HarmonyWindowSurface::Resize(int width, int height) {
    if (width < 0 || height < 0) {
        Detail::Fail<std::invalid_argument>("Picasso HarmonyOS window dimensions are negative");
    }
    width_  = width;
    height_ = height;
}

/**
 * @brief Returns the host-configured pixel extent.
 * @return Width and height of the current buffer.
 */
std::pair<int, int> HarmonyWindowSurface::PixelSize() const {
    return {width_, height_};
}

/**
 * @brief Requests a frame, waits out the consumer, copies pixels and returns the frame to the
 * queue.
 * @param image Native software frame.
 */
void HarmonyWindowSurface::Present(const Image& image) {
    if (image.Pixels().empty()) {
        return;
    }
    Frame frame{static_cast<OHNativeWindow*>(window_)};
    if (OH_NativeWindow_NativeWindowRequestBuffer(frame.window_, &frame.buffer_, &frame.fence_) !=
            0 ||
        frame.buffer_ == nullptr) {
        Detail::Fail<std::runtime_error>("Picasso could not acquire a HarmonyOS window buffer");
    }
    WaitForFence(frame.fence_);
    const auto* handle = OH_NativeWindow_GetBufferHandleFromNative(frame.buffer_);
    if (handle == nullptr || handle->fd < 0 || handle->size <= 0 || handle->stride <= 0 ||
        handle->width != image.Width() || handle->height != image.Height()) {
        Detail::Fail<std::runtime_error>(
            "Picasso HarmonyOS native buffer does not match the raster");
    }
    const auto format = DecodeFormat(handle->format);
    frame.bytes_      = static_cast<std::size_t>(handle->size);
    frame.mapping_ = mmap(nullptr, frame.bytes_, PROT_READ | PROT_WRITE, MAP_SHARED, handle->fd, 0);
    if (frame.mapping_ == MAP_FAILED) {
        Detail::Fail<std::runtime_error>("Picasso could not map the HarmonyOS CPU-write buffer");
    }
    auto bytes = std::span(static_cast<std::uint8_t*>(frame.mapping_), frame.bytes_);
    image.CopyTo(
        {bytes, handle->width, handle->height, static_cast<std::size_t>(handle->stride), format});
    if (munmap(frame.mapping_, frame.bytes_) != 0) {
        Detail::Fail<std::runtime_error>("Picasso could not unmap the HarmonyOS CPU-write buffer");
    }
    frame.mapping_ = MAP_FAILED;

    /*
     * Copying is complete, so no producer fence is needed. The acquired fence
     * remains caller-owned and is closed with the request scope.
     */
    if (OH_NativeWindow_NativeWindowFlushBuffer(frame.window_, frame.buffer_, -1, ::Region{}) !=
        0) {
        Detail::Fail<std::runtime_error>("Picasso could not submit the HarmonyOS native frame");
    }
    frame.buffer_ = nullptr;
}

}
