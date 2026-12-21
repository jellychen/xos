/**
 * @file win32-angle-api.h
 * @brief Declares the EGL ABI used by the runtime-loaded Win32 ANGLE renderer.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_ANGLE_API_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_ANGLE_API_H

#include <windows.h>

#include <string_view>

namespace XOS::UI::Detail {

/**
 * @brief Loads the paired ANGLE DLLs and shares EGL display initialization across windows.
 */
class Win32AngleApi {
public:

    /**
     * @brief Return the process-owned runtime, retaining its displays until shutdown.
     * @return Borrowed loader, which may be unavailable.
     */
    static Win32AngleApi& Get();

    /**
     * @brief Initialize and share the requested hardware platform display.
     * @param vulkan True for Vulkan, false for Direct3D 11.
     * @return EGLDisplay, or null if the selected platform is unavailable.
     */
    [[nodiscard]] void* GetDisplay(bool vulkan);

    /**
     * @brief Resolve a GL procedure in the paired ANGLE libraries.
     * @param name NUL-terminated procedure name.
     * @return Function address or null.
     */
    [[nodiscard]] PROC GetGlProc(const char* name) const noexcept;

    /**
     * @brief Check an extension on an initialized device.
     * @param display EGL display returned by GetDisplay.
     * @param name Complete extension name.
     * @return True when that device supports the extension.
     */
    [[nodiscard]] bool HasDisplayExtension(void* display, std::string_view name) const;

    /**
     * @brief Choose a config with an 8-bit RGBA framebuffer, ES2 support and no multisampling.
     */
    unsigned(WINAPI* choose_config_)(void*, const int*, void**, int, int*) = nullptr;

    /**
     * @brief Read a selected configuration attribute.
     */
    unsigned(WINAPI* get_config_attrib_)(void*, void*, int, int*) = nullptr;

    /**
     * @brief Select the client rendering API for context creation and binding.
     */
    unsigned(WINAPI* bind_api_)(unsigned) = nullptr;

    /**
     * @brief Query the API selected by the caller for subsequent restoration.
     */
    unsigned(WINAPI* query_api_)() = nullptr;

    /**
     * @brief Create an EGL context for the selected window configuration.
     */
    void*(WINAPI* create_context_)(void*, void*, void*, const int*) = nullptr;

    /**
     * @brief Destroy a context after Ganesh releases its graphics objects.
     */
    unsigned(WINAPI* destroy_context_)(void*, void*) = nullptr;

    /**
     * @brief Create an EGL window surface for a Win32 drawable.
     */
    void*(WINAPI* create_window_surface_)(void*, void*, HWND, const int*) = nullptr;

    /**
     * @brief Destroy an EGL surface after restoring the caller's binding.
     */
    unsigned(WINAPI* destroy_surface_)(void*, void*) = nullptr;

    /**
     * @brief Query EGL framebuffer dimensions.
     */
    unsigned(WINAPI* query_surface_)(void*, void*, int, int*) = nullptr;

    /**
     * @brief Bind a context and pair of draw/read surfaces on the calling thread.
     */
    unsigned(WINAPI* make_current_)(void*, void*, void*, void*) = nullptr;

    /**
     * @brief Read the calling thread's display.
     */
    void*(WINAPI* get_current_display_)() = nullptr;

    /**
     * @brief Read the calling thread's context.
     */
    void*(WINAPI* get_current_context_)() = nullptr;

    /**
     * @brief Read the calling thread's draw or read EGL surface.
     */
    void*(WINAPI* get_current_surface_)(int) = nullptr;

    /**
     * @brief Configure whether an EGL swap waits for another display tick.
     */
    unsigned(WINAPI* swap_interval_)(void*, int) = nullptr;

    /**
     * @brief Submit the native back buffer.
     */
    unsigned(WINAPI* swap_buffers_)(void*, void*) = nullptr;

    /**
     * @brief Find client- or display-level extension tokens reported by ANGLE.
     */
    const char*(WINAPI* query_string_)(void*, int) = nullptr;

private:

    /**
     * @brief Resolve the runtime from the application directory.
     */
    Win32AngleApi();

    /**
     * @brief Terminate each initialized display before unloading ANGLE.
     */
    ~Win32AngleApi();

    /**
     * @brief Module containing the EGL loader.
     */
    HMODULE egl_ = nullptr;

    /**
     * @brief Companion GLES module from the same application directory.
     */
    HMODULE gles_ = nullptr;

    /**
     * @brief Runtime initialization entry point.
     */
    unsigned(WINAPI* initialize_)(void*, int*, int*) = nullptr;

    /**
     * @brief Runtime display teardown entry point.
     */
    unsigned(WINAPI* terminate_)(void*) = nullptr;

    /**
     * @brief Resolve extension functions and GLES entries exported by EGL.
     */
    PROC(WINAPI* get_proc_address_)(const char*) = nullptr;

    /**
     * @brief Shared EGL display for the Vulkan target.
     */
    void* vulkan_display_ = nullptr;

    /**
     * @brief Shared EGL display for the D3D target.
     */
    void* d3d_display_ = nullptr;

    /**
     * @brief Whether all initial EGL procedures are available.
     */
    bool available_ = false;
};

}

#endif
