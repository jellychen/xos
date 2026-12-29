/**
 * @file win32-angle-api.cc
 * @brief Loads ANGLE from the executable directory and retains its hardware EGL displays.
 */

#include "win32-angle-api.h"

#include <mutex>
#include <string_view>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Test an exact EGL extension token in a nullable driver response.
 * @param list EGL extension string or null.
 * @param token Complete extension name.
 * @return True if ANGLE advertises the extension.
 */
bool HasExtension(const char* list, std::string_view token) {
    for (std::string_view names = list ? list : ""; !names.empty();) {
        const auto end = names.find(' ');
        if (names.substr(0, end) == token) {
            return true;
        }
        if (end == std::string_view::npos) {
            break;
        }
        names.remove_prefix(end + 1);
    }
    return false;
}

}

/**
 * @brief Restrict ANGLE loading to a paired runtime deployed with the application.
 */
Win32AngleApi::Win32AngleApi() {
    constexpr auto search = LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32;
    gles_                 = LoadLibraryExW(L"libGLESv2.dll", nullptr, search);
    egl_                  = gles_ ? LoadLibraryExW(L"libEGL.dll", nullptr, search) : nullptr;
    if (!egl_) {
        return;
    }
#define NXR_EGL_LOAD(member, symbol)                                           \
    member = reinterpret_cast<decltype(member)>(GetProcAddress(egl_, symbol)); \
    if (!member) {                                                             \
        return;                                                                \
    }
    NXR_EGL_LOAD(initialize_, "eglInitialize")
    NXR_EGL_LOAD(terminate_, "eglTerminate")
    NXR_EGL_LOAD(get_proc_address_, "eglGetProcAddress")
    NXR_EGL_LOAD(query_string_, "eglQueryString")
    NXR_EGL_LOAD(choose_config_, "eglChooseConfig")
    NXR_EGL_LOAD(get_config_attrib_, "eglGetConfigAttrib")
    NXR_EGL_LOAD(bind_api_, "eglBindAPI")
    NXR_EGL_LOAD(query_api_, "eglQueryAPI")
    NXR_EGL_LOAD(create_context_, "eglCreateContext")
    NXR_EGL_LOAD(destroy_context_, "eglDestroyContext")
    NXR_EGL_LOAD(create_window_surface_, "eglCreateWindowSurface")
    NXR_EGL_LOAD(destroy_surface_, "eglDestroySurface")
    NXR_EGL_LOAD(query_surface_, "eglQuerySurface")
    NXR_EGL_LOAD(make_current_, "eglMakeCurrent")
    NXR_EGL_LOAD(get_current_display_, "eglGetCurrentDisplay")
    NXR_EGL_LOAD(get_current_context_, "eglGetCurrentContext")
    NXR_EGL_LOAD(get_current_surface_, "eglGetCurrentSurface")
    NXR_EGL_LOAD(swap_interval_, "eglSwapInterval")
    NXR_EGL_LOAD(swap_buffers_, "eglSwapBuffers")
#undef NXR_EGL_LOAD
    available_ = true;
}

/**
 * @brief Retire driver state in dependency order after all application windows close.
 */
Win32AngleApi::~Win32AngleApi() {
    if (vulkan_display_) {
        terminate_(vulkan_display_);
    }
    if (d3d_display_ && d3d_display_ != vulkan_display_) {
        terminate_(d3d_display_);
    }
    if (egl_) {
        FreeLibrary(egl_);
    }
    if (gles_) {
        FreeLibrary(gles_);
    }
}

/**
 * @brief Keep each EGL display alive across the lifetime of independent windows.
 * @return Process-owned runtime.
 */
Win32AngleApi& Win32AngleApi::Get() {
    static Win32AngleApi api;
    return api;
}

/**
 * @brief Probe an explicit hardware platform without selecting the driver's default backend.
 * @param vulkan True to try ANGLE Vulkan.
 * @return Shared initialized EGL display, or null if unavailable.
 */
void* Win32AngleApi::GetDisplay(bool vulkan) {
    if (!available_) {
        return nullptr;
    }

    /*
     * The EGL registry assigns separate platform type tokens to these two hardware targets.
     */
    constexpr int         kExtensions         = 0x3055;
    constexpr int         kNone               = 0x3038;
    constexpr int         kPlatformAngle      = 0x3202;
    constexpr int         kPlatformType       = 0x3203;
    constexpr int         kPlatformDeviceType = 0x3209;
    constexpr int         kHardware           = 0x320A;
    constexpr int         kVulkan             = 0x3450;
    constexpr int         kD3d11              = 0x3208;
    static std::mutex     initialization;
    const std::lock_guard lock(initialization);
    auto&                 selected = vulkan ? vulkan_display_ : d3d_display_;
    if (selected) {
        return selected;
    }
    const auto* extensions = query_string_(nullptr, kExtensions);
    if (!HasExtension(extensions, "EGL_ANGLE_platform_angle") ||
        !HasExtension(
            extensions,
            vulkan ? "EGL_ANGLE_platform_angle_vulkan" : "EGL_ANGLE_platform_angle_d3d")) {
        return nullptr;
    }
    const auto getDisplay = reinterpret_cast<void*(WINAPI*)(unsigned, void*, const int*)>(
        get_proc_address_("eglGetPlatformDisplayEXT"));
    const int attributes[]{
        kPlatformType, vulkan ? kVulkan : kD3d11, kPlatformDeviceType, kHardware, kNone};
    auto* display = getDisplay ? getDisplay(kPlatformAngle, nullptr, attributes) : nullptr;
    if (display && initialize_(display, nullptr, nullptr)) {
        selected = display;
    }
    return selected;
}

/**
 * @brief Resolve core and extension GL entries against the selected runtime.
 * @param name NUL-terminated GLES procedure name.
 * @return Native procedure, or null if it is unavailable.
 */
PROC Win32AngleApi::GetGlProc(const char* name) const noexcept {
    if (const auto function = GetProcAddress(gles_, name)) {
        return function;
    }
    return get_proc_address_(name);
}

/**
 * @brief Check a driver capability without matching partial extension names.
 * @param display Initialized EGL display.
 * @param name Complete extension name.
 * @return True when this driver advertises the requested extension.
 */
bool Win32AngleApi::HasDisplayExtension(void* display, std::string_view name) const {
    constexpr int kExtensions = 0x3055;
    return HasExtension(query_string_(display, kExtensions), name);
}

}
