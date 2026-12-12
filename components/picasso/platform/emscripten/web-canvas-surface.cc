/**
 * @file web-canvas-surface.cc
 * @brief Synchronous Canvas 2D transfers from WebAssembly memory.
 */

#include "web-canvas-surface.h"
#include "../../core/failure.h"

#include <emscripten/em_js.h>

#include <stdexcept>

#if defined(EM_JS_DEPS)
EM_JS_DEPS(picasso_canvas, "$UTF8ToString");
#endif

/**
 * @brief Queries the backing dimensions or publishes one packed frame.
 * @param selector Null-terminated selector, empty for the module canvas.
 * @param size Two 32-bit dimensions, written on query and checked on upload.
 * @param pixels Straight RGBA bytes, or null for a dimension query.
 * @return One on success, zero when the host cannot access or update the canvas.
 */
// clang-format off
EM_JS(int, PicassoWebCanvas, (const char* selector, int* size, const unsigned char* pixels), {
    try {
        const query = UTF8ToString(selector);
        let canvas = query ? null : Module['canvas'];
        if (!canvas && typeof document !== 'undefined') {
            canvas = document.querySelector(query || '#canvas');
        }
        if (!canvas || typeof canvas.getContext !== 'function') {
            return 0;
        }
        const width = canvas.width;
        const height = canvas.height;
        const index = Number(size) / 4;
        if (!pixels) {
            if (width > 2147483647 || height > 2147483647) {
                return 0;
            }
            HEAP32[index] = width;
            HEAP32[index + 1] = height;
            return 1;
        }
        if (width !== HEAP32[index] || height !== HEAP32[index + 1]) {
            return 0;
        }
        const context = canvas.getContext('2d');
        if (!context) {
            return 0;
        }
        const frames = Module['picassoFrames'] || (Module['picassoFrames'] = new WeakMap());
        let frame = frames.get(canvas);
        if (!frame || frame.width !== width || frame.height !== height) {
            frame = context.createImageData(width, height);
            frames.set(canvas, frame);
        }
        const start = Number(pixels);
        frame.data.set(HEAPU8.subarray(start, start + frame.data.length));
        context.putImageData(frame, 0, 0);
        return 1;
    } catch (error) {
        return 0;
    }
});
// clang-format on

namespace XOS::Picasso {

/**
 * @brief Keeps a private copy of the browser selector.
 * @param selector CSS selector or null for the default canvas.
 */
WebCanvasSurface::WebCanvasSurface(const char* selector) : selector_(selector ? selector : "") {
}

/**
 * @brief Reads device pixels rather than the element's CSS layout rectangle.
 * @return Width and height of the canvas bitmap.
 */
std::pair<int, int> WebCanvasSurface::PixelSize() const {
    int size[2]{};
    if (!PicassoWebCanvas(selector_.c_str(), size, nullptr)) {
        Detail::Fail<std::runtime_error>("Picasso could not resolve the browser canvas");
    }
    return {size[0], size[1]};
}

/**
 * @brief Reports the byte encoding of the intermediate browser image.
 * @return Straight-alpha RGBA.
 */
std::optional<PixelFormat> WebCanvasSurface::OutputFormat() const noexcept {
    return PixelFormat::RGBA8888;
}

/**
 * @brief Exports visible pixels and synchronously replaces the browser bitmap.
 * @param image Current premultiplied CPU frame.
 */
void WebCanvasSurface::Present(const Image& image) {
    if (image.Pixels().empty()) {
        return;
    }
    int size[2]{image.Width(), image.Height()};
    rgba_.resize(static_cast<std::size_t>(image.Width()) * image.Height() * 4);
    image.CopyTo({rgba_, image.Width(), image.Height(), 0, PixelFormat::RGBA8888});
    if (!PicassoWebCanvas(selector_.c_str(), size, rgba_.data())) {
        Detail::Fail<std::runtime_error>("Picasso could not submit the browser canvas frame");
    }
}

}
