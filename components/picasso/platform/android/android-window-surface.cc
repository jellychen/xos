/**
 * @file android-window-surface.cc
 * @brief Native Android buffer locking and CPU pixel presentation.
 */

#include "android-window-surface.h"
#include "../../core/failure.h"

#include <android/native_window.h>

#include <limits>
#include <stdexcept>

namespace XOS::Picasso {

namespace {

/**
 * @brief Ends a native window lock even when error handling unwinds the draw.
 */
struct WindowLock {
    /**
     * @brief Borrowed native window, cleared after an explicit successful post attempt.
     */
    ANativeWindow* window_;

    /**
     * @brief Ends an outstanding lock using the native window API.
     */
    ~WindowLock() {
        if (window_) {
            ANativeWindow_unlockAndPost(window_);
        }
    }
};

}

/**
 * @brief Retains the Android native window for the adapter's lifetime.
 * @param window Native window pointer.
 */
AndroidWindowSurface::AndroidWindowSurface(void* window) : window_(window) {
    if (window_ == nullptr) {
        Detail::Fail<std::invalid_argument>("Picasso requires an Android native window");
    }
    ANativeWindow_acquire(static_cast<ANativeWindow*>(window_));
}

/**
 * @brief Releases the Android window acquired by the constructor.
 */
AndroidWindowSurface::~AndroidWindowSurface() {
    ANativeWindow_release(static_cast<ANativeWindow*>(window_));
}

/**
 * @brief Obtains the width and height of the native window.
 * @return Buffer width and height.
 */
std::pair<int, int> AndroidWindowSurface::PixelSize() const {
    auto*     window = static_cast<ANativeWindow*>(window_);
    const int width  = ANativeWindow_getWidth(window);
    const int height = ANativeWindow_getHeight(window);
    if (width < 0 || height < 0) {
        Detail::Fail<std::runtime_error>("Picasso could not query the Android native window");
    }
    return {width, height};
}

/**
 * @brief Exports a CPU frame to a matching native buffer.
 * @param image Native premultiplied frame.
 */
void AndroidWindowSurface::Present(const Image& image) {
    if (image.Pixels().empty()) {
        return;
    }
    auto*                window = static_cast<ANativeWindow*>(window_);
    ANativeWindow_Buffer buffer{};
    if (ANativeWindow_lock(window, &buffer, nullptr) != 0) {
        Detail::Fail<std::runtime_error>("Picasso could not lock the Android native window");
    }

    WindowLock lock{window};
    {
        /*
         * The stride supplied by the native window is in pixels, including any
         * row alignment. Never infer a tightly packed target from its nominal width.
         */
        const auto format = buffer.format == AHARDWAREBUFFER_FORMAT_R5G6B5_UNORM
                                ? PixelFormat::RGB565
                            : buffer.format == AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM
                                ? PixelFormat::RGBX8888
                                : PixelFormat::RGBA8888_PREMULTIPLIED;
        if (buffer.bits == nullptr || buffer.width != image.Width() ||
            buffer.height != image.Height() || buffer.stride < buffer.width ||
            (buffer.format != AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM &&
             buffer.format != AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM &&
             buffer.format != AHARDWAREBUFFER_FORMAT_R5G6B5_UNORM)) {
            Detail::Fail<std::runtime_error>("Picasso Android native buffer layout is unsupported");
        }
        const std::size_t pixelSize = format == PixelFormat::RGB565 ? 2 : 4;
        const auto        stride    = static_cast<std::size_t>(buffer.stride) * pixelSize;
        if (static_cast<std::size_t>(buffer.stride) >
                std::numeric_limits<std::size_t>::max() / pixelSize ||
            static_cast<std::size_t>(buffer.height) >
                std::numeric_limits<std::size_t>::max() / stride) {
            Detail::Fail<std::length_error>("Picasso Android native buffer size overflows");
        }
        auto bytes = std::span(static_cast<std::uint8_t*>(buffer.bits), stride * buffer.height);
        image.CopyTo({bytes, buffer.width, buffer.height, stride, format});
    }
    lock.window_ = nullptr;
    if (ANativeWindow_unlockAndPost(window) != 0) {
        Detail::Fail<std::runtime_error>("Picasso could not post the Android native frame");
    }
}

}
