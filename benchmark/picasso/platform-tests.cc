/**
 * @file platform-tests.cc
 * @brief Verifies the public window factory without requiring exceptions or a filesystem.
 */

#include "components/picasso/picasso.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <span>
#include <utility>

#if defined(XOS_PICASSO_HAS_WEB_CANVAS)
#include <emscripten/emscripten.h>
#endif

namespace {

using namespace XOS::Picasso;

/**
 * @brief Compares public adapter availability with the linked renderer.
 * @return True when all compiled protocols and only those protocols are reported.
 */
bool CheckProtocols() {
    /*
     * The host callback also works in a build with no native window SDK.
     */
    constexpr WindowSystem kEnabled[] = {
        WindowSystem::HOST,
#if defined(XOS_PICASSO_HAS_APPKIT)
        WindowSystem::APPKIT,
#endif
#if defined(XOS_PICASSO_HAS_UIKIT)
        WindowSystem::UIKIT,
#endif
#if defined(XOS_PICASSO_HAS_WATCHKIT)
        WindowSystem::WATCHKIT,
#endif
#if defined(XOS_PICASSO_HAS_WIN32)
        WindowSystem::WIN32_WINDOW,
#endif
#if defined(XOS_PICASSO_HAS_ANDROID_WINDOW)
        WindowSystem::ANDROID_NATIVE,
#endif
#if defined(XOS_PICASSO_HAS_HARMONY_WINDOW)
        WindowSystem::HARMONY,
#endif
#if defined(XOS_PICASSO_HAS_X11)
        WindowSystem::X11,
#endif
#if defined(XOS_PICASSO_HAS_WAYLAND)
        WindowSystem::WAYLAND,
#endif
#if defined(XOS_PICASSO_HAS_HAIKU)
        WindowSystem::HAIKU_VIEW,
#endif
#if defined(XOS_PICASSO_HAS_WEB_CANVAS)
        WindowSystem::WEB_CANVAS,
#endif
    };
    for (int index = 1; index <= static_cast<int>(WindowSystem::HOST); ++index) {
        const auto system   = static_cast<WindowSystem>(index);
        const bool expected = std::ranges::find(kEnabled, system) != std::end(kEnabled);
        if (Platform::Supports(system) != expected) {
            return false;
        }
    }
    return !Platform::TargetName().empty() &&
           Platform::Supports(WindowSystem::AUTOMATIC) == (std::size(kEnabled) > 1);
}

/**
 * @brief Records observations while a borrowed frame is still valid.
 */
struct Receiver {
    /**
     * @brief Current canvas raster address used to detect unnecessary frame copies.
     */
    const std::uint32_t* expected_ = nullptr;

    /**
     * @brief Last observed pixel inside the dirty rectangle.
     */
    std::uint32_t pixel_ = 0;

    /**
     * @brief Number of submissions with matching storage, dimensions and background.
     */
    int frames_ = 0;
};

/**
 * @brief Samples the submitted backing store without retaining the borrowed frame.
 * @param context Application-owned receiver.
 * @param image Current raster, valid until the callback returns.
 */
void Receive(void* context, const Image& image) {
    auto& receiver = *static_cast<Receiver*>(context);
    if (image.Width() == 5 && image.Height() == 3 && receiver.expected_ == image.Row(0).data() &&
        image.Row(0)[0] == 0xff123456u) {
        receiver.pixel_ = image.Row(2)[4];
        ++receiver.frames_;
    }
}

/**
 * @brief Checks callback selection, pixel format, dirty updates and ownership after a move.
 * @param system Explicit or inferred host adapter.
 * @return True when each flush publishes exactly one matching frame.
 */
bool CheckHost(WindowSystem system) {
    /*
     * No native handle is needed for a host-provided submission function.
     */
    Receiver     receiver;
    NativeWindow window;
    window.system_    = system;
    window.surface_   = &receiver;
    window.width_     = 5;
    window.height_    = 3;
    window.present_   = Receive;
    auto       canvas = Platform::CreateCanvas(window);
    const auto info   = canvas.GetInfo();
    if (info.width_ != 5 || info.height_ != 3 || info.target_ != CanvasTarget::WINDOW ||
        info.output_format_ != PixelFormat::ARGB32_PREMULTIPLIED || info.output_stride_ != 20) {
        return false;
    }
    receiver.expected_ = canvas.Target().Row(0).data();
    canvas.Clear(0xff123456u);
    if (receiver.frames_ != 0) {
        return false;
    }
    canvas.Flush();
    if (receiver.frames_ != 1 || receiver.pixel_ != 0xff123456u) {
        return false;
    }

    /*
     * Retain the same driver context and pixel allocation across a canvas move.
     */
    auto moved = std::move(canvas);
    moved.Clear(Region(PixelRect{4, 2, 5, 3}), 0x80800000u);
    moved.Flush();
    return receiver.frames_ == 2 && receiver.pixel_ == 0x80800000u && moved.EncodePng().size() > 32;
}

/**
 * @brief Checks a premultiplied BGRA display at an unaligned address with optional row padding.
 * @param stride Distance in bytes between two visible four-byte rows.
 * @return True when the transfer preserves channel order, alpha and all guard bytes.
 */
bool CheckDisplayBuffer(std::size_t stride) {
    /*
     * Supply exactly one visible word on the last row. Neither the prefix nor
     * the trailing guard belongs to the caller's declared pixel storage.
     */
    std::array<std::uint8_t, 16> storage;
    storage.fill(0x55);
    const auto bytes = std::span(storage).subspan(1, stride + 4);
    bytes[0]         = 0x30;
    bytes[1]         = 0x20;
    bytes[2]         = 0x10;
    bytes[3]         = 0x80;
    auto canvas      = Platform::CreateCanvas(
        PixelBuffer{bytes, 1, 2, stride, PixelFormat::BGRA8888_PREMULTIPLIED});
    if (canvas.Target().Row(0)[0] != 0x80102030u || canvas.Target().Row(1)[0] != 0x55555555u) {
        return false;
    }
    canvas.Clear(Region(PixelRect{0, 1, 1, 2}), 0x80406070u);
    canvas.Flush();
    for (std::size_t index = 4; index < stride; ++index) {
        if (bytes[index] != 0x55) {
            return false;
        }
    }
    return storage[0] == 0x55 && storage[1 + bytes.size()] == 0x55 && bytes[stride] == 0x70 &&
           bytes[stride + 1] == 0x60 && bytes[stride + 2] == 0x40 && bytes[stride + 3] == 0x80;
}

#if defined(XOS_PICASSO_HAS_WEB_CANVAS)
/**
 * @brief Reads straight-alpha pixels back from an actual browser Canvas 2D target.
 * @return True on success or when running without a browser document.
 */
bool CheckWebCanvas() {
    if (!EM_ASM_INT({ return typeof document != 'undefined'; })) {
        return true;
    }

    /*
     * Exercise selector ownership and conversion from premultiplied CPU pixels.
     */
    // clang-format off
    EM_ASM({
        const element = document.createElement('canvas');
        element.id = 'picasso-test';
        element.width = 5;
        element.height = 3;
        document.body.appendChild(element);
    });
    // clang-format on
    char         selector[] = "#picasso-test";
    NativeWindow window;
    window.selector_ = selector;
    auto canvas      = Platform::CreateCanvas(window);
    selector[0]      = 0;
    canvas.Clear(0xff123456u);
    canvas.Flush();
    canvas.Clear(Region(PixelRect{4, 2, 5, 3}), 0x80800000u);
    canvas.Flush();

    // clang-format off
    return EM_ASM_INT({
        const element = document.getElementById('picasso-test');
        const data = element.getContext('2d').getImageData(0, 0, 5, 3).data;
        element.remove();
        return data[0] === 18 && data[1] === 52 && data[2] === 86 && data[3] === 255 &&
               data[56] === 255 && data[57] === 0 && data[58] === 0 && data[59] === 128;
    });
    // clang-format on
}
#endif

}

/**
 * @brief Exercises the same public factory on native, embedded and WebAssembly targets.
 * @return Zero on success, or the failed test stage.
 */
int main() {
    if (!CheckProtocols()) {
        return 1;
    }
    if (!CheckHost(WindowSystem::AUTOMATIC) || !CheckHost(WindowSystem::HOST)) {
        return 2;
    }

    /*
     * Memory canvases must remain available even with every window adapter disabled.
     */
    std::array<std::uint32_t, 15> pixels{};
    auto                          canvas = Platform::CreateCanvas(5, 3, pixels);
    canvas.Clear(0xffabcdefu);
    if (pixels.front() != 0xffabcdefu || pixels.back() != 0xffabcdefu) {
        return 3;
    }
    if (!CheckDisplayBuffer(4) || !CheckDisplayBuffer(9)) {
        return 4;
    }
#if defined(XOS_PICASSO_HAS_WEB_CANVAS)
    if (!CheckWebCanvas()) {
        return 5;
    }
#endif
    std::puts(Platform::TargetName().data());
    return 0;
}
