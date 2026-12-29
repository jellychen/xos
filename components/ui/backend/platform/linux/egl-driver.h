/**
 * @file egl-driver.h
 * @brief Keeps EGL dispatch paired with its system or application-bundled driver.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_EGL_DRIVER_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_EGL_DRIVER_H

#include <EGL/egl.h>
#include <filesystem>

namespace XOS::UI::Detail {

class EglDriver;

/**
 * @brief EGL display and the procedure table that owns its native handles.
 */
struct EglDisplay {
    /**
     * @brief Initialized EGL display valid until its desktop connection closes.
     */
    EGLDisplay handle_ = EGL_NO_DISPLAY;

    /**
     * @brief Driver that created the display, or null before initialization.
     */
    const EglDriver* driver_ = nullptr;
};

/**
 * @brief Resolves EGL procedures without mixing object handles across providers.
 */
class EglDriver final {
public:

    /**
     * @brief Use the statically selected system EGL library.
     * @return Borrowed process-lifetime driver.
     */
    [[nodiscard]] static const EglDriver& System();

    /**
     * @brief Exact loader location for clients sharing this EGL provider, empty for system EGL.
     * @return Filesystem directory used for library lookup.
     */
    [[nodiscard]] const std::filesystem::path& LibraryDirectory() const noexcept {
        return directory_;
    }

    /**
     * @brief Load the EGL runtime deployed in the executable's angle subdirectory.
     * @return Borrowed process-lifetime driver or null if the runtime is absent.
     */
    [[nodiscard]] static const EglDriver* Angle();

    /**
     * @brief Initialize an EGL display on the supplied native connection.
     * @param platform EGL X11 or Wayland platform token.
     * @param native Native Xlib or Wayland connection.
     * @param screen X11 screen index, or -1 for the platform default.
     * @return EGL display paired with this driver.
     */
    [[nodiscard]] EglDisplay OpenDisplay(EGLenum platform, void* native, int screen) const noexcept;

    /**
     * @brief Look up a procedure through the correct GLES/EGL implementation.
     */
    decltype(&eglGetProcAddress) get_proc_address_ = nullptr;

    /**
     * @brief Query the initialized display through its own EGL implementation.
     * @param display Native display connection.
     * @return Extension string reported by the native implementation.
     */
    [[nodiscard]] const char* Extensions(EGLDisplay display) const noexcept {
        return query_string_ ? query_string_(display, EGL_EXTENSIONS) : nullptr;
    }

    /**
     * @brief Enumerate buffer configurations.
     */
    decltype(&eglChooseConfig) choose_config_ = nullptr;

    /**
     * @brief Read a selected buffer configuration property.
     */
    decltype(&eglGetConfigAttrib) get_config_attrib_ = nullptr;

    /**
     * @brief Create an EGL surface on a native X11 or Wayland drawable.
     */
    decltype(&eglCreatePlatformWindowSurface) create_window_surface_ = nullptr;

    /**
     * @brief Retire a window surface.
     */
    decltype(&eglDestroySurface) destroy_surface_ = nullptr;

    /**
     * @brief Query the calling thread's client rendering API.
     */
    decltype(&eglQueryAPI) query_api_ = nullptr;

    /**
     * @brief Select the client rendering API used by the calling thread.
     */
    decltype(&eglBindAPI) bind_api_ = nullptr;

    /**
     * @brief Create a GLES context for a chosen configuration.
     */
    decltype(&eglCreateContext) create_context_ = nullptr;

    /**
     * @brief Retire a GLES context.
     */
    decltype(&eglDestroyContext) destroy_context_ = nullptr;

    /**
     * @brief Set the native presentation interval of the bound window surface.
     */
    decltype(&eglSwapInterval) swap_interval_ = nullptr;

    /**
     * @brief Submit the current native EGL buffer.
     */
    decltype(&eglSwapBuffers) swap_buffers_ = nullptr;

    /**
     * @brief Physical dimensions of the actual window framebuffer.
     */
    decltype(&eglQuerySurface) query_surface_ = nullptr;

    /**
     * @brief Return the EGL display that is current on the calling thread.
     */
    decltype(&eglGetCurrentDisplay) current_display_ = nullptr;

    /**
     * @brief Return the EGL surface that is current for a selected read or draw slot.
     */
    decltype(&eglGetCurrentSurface) current_surface_ = nullptr;

    /**
     * @brief Return the calling thread's bound GLES context.
     */
    decltype(&eglGetCurrentContext) current_context_ = nullptr;

    /**
     * @brief Bind a context and the current draw and read surfaces.
     */
    decltype(&eglMakeCurrent) make_current_ = nullptr;

    /**
     * @brief Release an initialized display with the native connection still alive.
     */
    decltype(&eglTerminate) terminate_ = nullptr;

private:

    /**
     * @brief Resolve either the linked system procedures or the deployed ANGLE module.
     * @param angle True to load the application-bundled library.
     */
    explicit EglDriver(bool angle);

    /**
     * @brief Release the optional ANGLE module when the desktop process shuts down.
     */
    ~EglDriver();

    /**
     * @brief Runtime handle for the isolated ANGLE EGL library.
     */
    void* module_ = nullptr;

    /**
     * @brief Directory containing the application's paired ANGLE libraries.
     */
    std::filesystem::path directory_;

    /**
     * @brief Read the driver extension string before selecting the platform.
     */
    decltype(&eglQueryString) query_string_ = nullptr;

    /**
     * @brief Initialize a newly requested EGL display.
     */
    decltype(&eglInitialize) initialize_ = nullptr;

    /**
     * @brief Select either the system WSI or explicit ANGLE Vulkan platform.
     */
    decltype(&eglGetPlatformDisplay) get_platform_display_ = nullptr;

    /**
     * @brief True when all required entry points have been resolved.
     */
    bool available_ = false;
};

/**
 * @brief Release a desktop connection's initialized display.
 * @param display Owned display and its matching driver, or an empty display.
 */
void CloseEglDisplay(EglDisplay display) noexcept;

}

#endif
