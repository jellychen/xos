/**
 * @file platform.h
 * @brief Unified factories for native windows, framebuffers and memory canvases.
 */

#ifndef XOS_PICASSO_PLATFORM_PLATFORM_H
#define XOS_PICASSO_PLATFORM_PLATFORM_H

#include "../core/canvas.h"
#include "../core/framebuffer-surface.h"

#include <string_view>

#if defined(XOS_PICASSO_HAS_CORE_VIDEO)
struct __CVBuffer;
#endif

namespace XOS::Picasso {

/*
 * Preserve the original enumerator spellings even when an SDK supplies
 * command-line macros of the same name. New code can use the qualified names.
 */
#pragma push_macro("WIN32")
#pragma push_macro("ANDROID")
#undef WIN32
#undef ANDROID

/**
 * @brief Selects a native window protocol without exposing SDK types to the raster API.
 */
enum class WindowSystem {
    /**
     * @brief Selects a host callback, a display protocol or the target's native view.
     */
    AUTOMATIC,

    /**
     * @brief AppKit view on macOS.
     */
    APPKIT,

    /**
     * @brief UIKit view on iOS, iPadOS, tvOS or visionOS.
     */
    UIKIT,

    /**
     * @brief Win32 client window.
     */
    WIN32_WINDOW,

    /**
     * @brief X11 drawable and connection.
     */
    X11,

    /**
     * @brief Wayland surface and shared-memory global.
     */
    WAYLAND,

    /**
     * @brief Android or Wear OS ANativeWindow.
     */
    ANDROID_NATIVE,

    /**
     * @brief HarmonyOS or OpenHarmony OHNativeWindow.
     */
    HARMONY,

    /**
     * @brief WatchKit image receiving frames on watchOS.
     */
    WATCHKIT,

    /**
     * @brief Haiku Interface Kit view.
     */
    HAIKU_VIEW,

    /**
     * @brief HTML canvas selected in the Emscripten browser runtime.
     */
    WEB_CANVAS,

    /**
     * @brief Synchronous host presentation of the canvas's native pixels.
     */
    HOST,

    /**
     * @brief Compatible spelling for clients without the WIN32 macro.
     */
    WIN32 = WIN32_WINDOW,

    /**
     * @brief Compatible spelling for clients without the ANDROID macro.
     */
    ANDROID = ANDROID_NATIVE,
};

#pragma pop_macro("ANDROID")
#pragma pop_macro("WIN32")

/**
 * @brief Carrier for the native handles already created and configured by the application.
 */
struct NativeWindow {
    /**
     * @brief Window protocol selected explicitly or inferred from the handles.
     */
    WindowSystem system_ = WindowSystem::AUTOMATIC;

    /**
     * @brief Borrowed native view, window or opaque context for a host callback.
     */
    void* surface_ = nullptr;

    /**
     * @brief Borrowed X11 display or Wayland shared memory global.
     */
    void* display_ = nullptr;

    /**
     * @brief Numeric X11 drawable resource ID.
     */
    unsigned long id_ = 0;

    /**
     * @brief Pixel width for Wayland, HarmonyOS, WatchKit and host presentation.
     */
    int width_ = 0;

    /**
     * @brief Pixel height for Wayland, HarmonyOS, WatchKit and host presentation.
     */
    int height_ = 0;

    /**
     * @brief Integer Wayland buffer scale, with one as the default.
     */
    int scale_ = 1;

    /**
     * @brief Browser canvas CSS selector, copied on creation. Defaults to #canvas.
     */
    const char* selector_ = nullptr;

    /**
     * @brief Receives surface_ and the borrowed raster on Flush. Finish reading before returning.
     */
    void (*present_)(void* context, const Image& image) = nullptr;
};

/**
 * @brief Creates the same CPU Canvas for each supported destination.
 */
class Platform {
public:

    /**
     * @brief Queries the target selected when the renderer was built.
     * @return Stable lowercase backend identifier with static lifetime.
     */
    [[nodiscard]] static std::string_view TargetName() noexcept;

    /**
     * @brief Checks which display protocols the linked renderer can construct.
     * @param system Explicit window protocol or AUTOMATIC for a built-in window adapter.
     * @return True when compiled in. HOST is always available with a submission callback.
     */
    [[nodiscard]] static bool Supports(WindowSystem system) noexcept;

    /**
     * @brief Draws into a caller-owned native image.
     * @param image Image borrowed for the canvas lifetime.
     * @return Canvas bound to that image.
     */
    [[nodiscard]] static Canvas CreateCanvas(Image& image) noexcept;

#if defined(XOS_PICASSO_HAS_CORE_VIDEO)
    /**
     * @brief Locks a nonplanar BGRA pixel buffer and draws directly into its mapped rows.
     * @param buffer A CVPixelBufferRef holding premultiplied BGRA bytes. Retained for the scope.
     * @return Canvas owning the CPU write lock until destruction. Finish GPU work before entry
     * and hand the surface to the next consumer after the canvas leaves scope.
     * @throws std::invalid_argument For an unsupported format or incompatible row layout.
     * @throws std::runtime_error If Core Video cannot grant a CPU write lock.
     */
    [[nodiscard]] static Canvas CreateCanvas(::__CVBuffer* buffer);
#endif

    /**
     * @brief Draws directly into caller-owned native words.
     * @param width Pixel width.
     * @param height Pixel height.
     * @param pixels Tightly packed writable memory.
     * @return Canvas borrowing that memory.
     */
    [[nodiscard]] static Canvas
    CreateCanvas(int width, int height, std::span<std::uint32_t> pixels);

    /**
     * @brief Creates a software backing store and exports it to external pixel memory.
     * @param buffer Destination layout retained until canvas destruction.
     * @return Canvas whose Flush writes the external buffer.
     */
    [[nodiscard]] static Canvas CreateCanvas(PixelBuffer buffer);

    /**
     * @brief Uses an existing host or RTOS display adapter.
     * @param surface Adapter borrowed for the canvas lifetime.
     * @return Canvas whose Flush presents through the adapter.
     */
    [[nodiscard]] static Canvas CreateCanvas(WindowSurface& surface);

    /**
     * @brief Uses a framebuffer and optional synchronous display-driver callback.
     * @param buffer Caller-owned transfer buffer.
     * @param submit Synchronous driver callback, or null for a framebuffer only.
     * @param context User data for the callback.
     * @return Canvas retaining the framebuffer adapter.
     */
    [[nodiscard]] static Canvas
    CreateCanvas(PixelBuffer buffer, FramebufferSurface::Submit submit, void* context = nullptr);

    /**
     * @brief Builds and owns the appropriate adapter for an existing native window.
     * @param window Native handles and optional buffer dimensions.
     * @return Canvas whose Flush presents to that window.
     * @throws std::invalid_argument If the native backend was not compiled.
     */
    [[nodiscard]] static Canvas CreateCanvas(const NativeWindow& window);
};

}

#endif
