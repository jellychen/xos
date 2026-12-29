/**
 * @file win32-file-drop.h
 * @brief Owns an OLE file drop registration for one Win32 window.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WIN32_FILE_DROP_H
#define NXR_UI_BACKEND_PLATFORM_WIN32_FILE_DROP_H

#include <windows.h>

namespace XOS::UI {
class Window;
}

namespace XOS::UI::Detail {

/**
 * @brief Manages the file-only OLE drop target and its thread-local OLE lifetime.
 */
class Win32FileDrop final {
public:

    /**
     * @brief Register a copy-only receiver on the window's UI thread.
     * @param handle Window receiving Explorer file drops.
     * @param window Borrowed backend lifetime, released before HWND teardown.
     */
    Win32FileDrop(HWND handle, Window& window);

    /**
     * @brief Revoke the OLE registration and release the local initialization reference.
     */
    ~Win32FileDrop();

    /**
     * @brief Prevent copying of the win32 file drop instance.
     */
    Win32FileDrop(const Win32FileDrop&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    Win32FileDrop& operator=(const Win32FileDrop&) = delete;

private:

    class Target;

    /**
     * @brief Borrowed HWND for the registration.
     */
    HWND handle_;

    /**
     * @brief Retained COM target, when registration succeeded.
     */
    Target* target_ = nullptr;

    /**
     * @brief True when OleInitialize returned a reference to balance on teardown.
     */
    bool initialized_ = false;
};

}

#endif
