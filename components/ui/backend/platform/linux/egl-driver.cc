/**
 * @file egl-driver.cc
 * @brief Loads system EGL or an application-local ANGLE Vulkan provider on Linux.
 */

#include "egl-driver.h"

#include "desktop-egl-displays.h"

#include <dlfcn.h>

#include <filesystem>
#include <string_view>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Match a complete extension token in an EGL driver response.
 * @param list Space-separated extensions, or null.
 * @param token Complete extension name.
 * @return True when the extension is supported.
 */
bool HasExtension(const char* list, std::string_view token) {
    for (std::string_view rest = list ? list : ""; !rest.empty();) {
        const auto end = rest.find(' ');
        if (rest.substr(0, end) == token) {
            return true;
        }
        if (end == std::string_view::npos) {
            break;
        }
        rest.remove_prefix(end + 1);
    }
    return false;
}

}

/**
 * @brief Resolve the procedures from exactly one implementation.
 * @param angle True for the application-bundled library.
 */
EglDriver::EglDriver(bool angle) {
    if (angle) {
        std::error_code error;
        const auto      executable = std::filesystem::read_symlink("/proc/self/exe", error);
        if (error) {
            return;
        }
        directory_         = executable.parent_path() / "angle";
        const auto library = directory_ / "libEGL.so";
        module_            = dlopen(library.c_str(), RTLD_LOCAL | RTLD_NOW);
        if (!module_) {
            return;
        }
    }
#define NXR_EGL_RESOLVE(member, symbol)                                                       \
    member = angle ? reinterpret_cast<decltype(member)>(dlsym(module_, #symbol)) : &::symbol; \
    if (!member) {                                                                            \
        return;                                                                               \
    }
    NXR_EGL_RESOLVE(get_proc_address_, eglGetProcAddress)
    NXR_EGL_RESOLVE(choose_config_, eglChooseConfig)
    NXR_EGL_RESOLVE(get_config_attrib_, eglGetConfigAttrib)
    NXR_EGL_RESOLVE(create_window_surface_, eglCreatePlatformWindowSurface)
    NXR_EGL_RESOLVE(destroy_surface_, eglDestroySurface)
    NXR_EGL_RESOLVE(query_api_, eglQueryAPI)
    NXR_EGL_RESOLVE(bind_api_, eglBindAPI)
    NXR_EGL_RESOLVE(create_context_, eglCreateContext)
    NXR_EGL_RESOLVE(destroy_context_, eglDestroyContext)
    NXR_EGL_RESOLVE(swap_interval_, eglSwapInterval)
    NXR_EGL_RESOLVE(swap_buffers_, eglSwapBuffers)
    NXR_EGL_RESOLVE(query_surface_, eglQuerySurface)
    NXR_EGL_RESOLVE(current_display_, eglGetCurrentDisplay)
    NXR_EGL_RESOLVE(current_surface_, eglGetCurrentSurface)
    NXR_EGL_RESOLVE(current_context_, eglGetCurrentContext)
    NXR_EGL_RESOLVE(make_current_, eglMakeCurrent)
    NXR_EGL_RESOLVE(terminate_, eglTerminate)
    NXR_EGL_RESOLVE(query_string_, eglQueryString)
    NXR_EGL_RESOLVE(initialize_, eglInitialize)
    NXR_EGL_RESOLVE(get_platform_display_, eglGetPlatformDisplay)
#undef NXR_EGL_RESOLVE
    available_ = true;
}

/**
 * @brief Release the loader after all desktop connections have been retired.
 */
EglDriver::~EglDriver() {
    if (module_) {
        dlclose(module_);
    }
}

/**
 * @brief Return the linked system implementation used for native EGL compatibility.
 * @return Borrowed procedure table.
 */
const EglDriver& EglDriver::System() {
    static const EglDriver driver(false);
    return driver;
}

/**
 * @brief Probe the deployed ANGLE library once across the application's native connections.
 * @return Borrowed procedure table, or null when unavailable.
 */
const EglDriver* EglDriver::Angle() {
    static const EglDriver driver(true);
    return driver.available_ ? &driver : nullptr;
}

/**
 * @brief Create an EGL display using the caller's native connection type.
 * @param platform EGL native platform identifier.
 * @param native Native Xlib or Wayland display pointer.
 * @param screen X11 screen index, or -1 for the platform default.
 * @return Initialized display with its matching driver.
 */
EglDisplay EglDriver::OpenDisplay(EGLenum platform, void* native, int screen) const noexcept {
    EGLDisplay handle = EGL_NO_DISPLAY;
    if (module_) {
        constexpr EGLenum   kPlatformAngle  = 0x3202;
        constexpr EGLAttrib kPlatformType   = 0x3203;
        constexpr EGLAttrib kPlatformDevice = 0x3209;
        constexpr EGLAttrib kHardware       = 0x320A;
        constexpr EGLAttrib kNativePlatform = 0x348F;
        constexpr EGLAttrib kVulkan         = 0x3450;
        const auto*         extensions      = query_string_(EGL_NO_DISPLAY, EGL_EXTENSIONS);
        if (!HasExtension(extensions, "EGL_ANGLE_platform_angle") ||
            !HasExtension(extensions, "EGL_ANGLE_platform_angle_vulkan")) {
            return {};
        }
        const EGLAttrib attributes[]{
            kPlatformType,
            kVulkan,
            kPlatformDevice,
            kHardware,
            kNativePlatform,
            platform,
            EGL_NONE};
        handle = get_platform_display_(kPlatformAngle, native, attributes);
    } else {
        constexpr EGLAttrib kX11Screen = 0x31D6;
        const EGLAttrib     attributes[]{kX11Screen, screen, EGL_NONE};
        handle = get_platform_display_(platform, native, screen >= 0 ? attributes : nullptr);
    }
    return handle != EGL_NO_DISPLAY && initialize_(handle, nullptr, nullptr)
               ? EglDisplay{handle, this}
               : EglDisplay{};
}

/**
 * @brief Retire an EGL display while its X11 or Wayland connection is still usable.
 * @param display Display returned by its driver.
 */
void CloseEglDisplay(EglDisplay display) noexcept {
    if (display.driver_) {
        display.driver_->terminate_(display.handle_);
    }
}

/**
 * @brief Lazily initialize the requested EGL provider for this connection.
 * @param platform Native EGL platform token.
 * @param native Desktop connection.
 * @param angle True for ANGLE, false for system EGL.
 * @param screen X11 screen index, or -1 for the platform default.
 * @return Cached provider and handle, or an empty result when unavailable.
 */
EglDisplay DesktopEglDisplays::Get(EGLenum platform, void* native, bool angle, int screen) {
    auto& display = displays_[angle];
    if (!display) {
        const auto* driver = angle ? EglDriver::Angle() : &EglDriver::System();
        display            = driver ? driver->OpenDisplay(platform, native, screen) : EglDisplay{};
    }
    return *display;
}

/**
 * @brief Terminate EGL displays while the underlying native connection can still service requests.
 */
void DesktopEglDisplays::Close() noexcept {
    for (auto& display : displays_) {
        if (display) {
            CloseEglDisplay(*display);
            display.reset();
        }
    }
}

}
