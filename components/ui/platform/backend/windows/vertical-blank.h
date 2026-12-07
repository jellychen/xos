/**
 * @file vertical-blank.h
 * @brief Waits for DXGI vertical blank without blocking the Win32 message thread.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_WINDOWS_VERTICAL_BLANK_H
#define NXR_UI_PLATFORM_BACKEND_WINDOWS_VERTICAL_BLANK_H

#include <windows.h>
#include <dxgi.h>

#include <condition_variable>
#include <mutex>
#include <thread>

namespace XOS::UI::Detail {

/**
 * @brief Owns a lazy native display wait thread for a Win32 window.
 */
class VerticalBlank final {
public:

    /**
     * @brief Store the window and message used for UI-thread frame delivery.
     * @param window Live HWND that outlives this wait thread.
     * @param message Private Win32 window message.
     */
    VerticalBlank(HWND window, UINT message);

    /**
     * @brief Join the wait thread before the HWND is destroyed.
     */
    ~VerticalBlank();

    /**
     * @brief Queue an output for one DXGI vertical blank wait.
     * @param output Current monitor interface retained until the wait completes.
     * @param token Application request token checked by the window procedure.
     */
    void Request(IDXGIOutput* output, WPARAM token);

private:

    /**
     * @brief Wait for display jobs and post their result to the UI thread.
     */
    void Run() noexcept;

    /**
     * @brief Borrowed HWND used solely for PostMessage.
     */
    HWND window_ = nullptr;

    /**
     * @brief Proxy message identifying a native vertical blank result.
     */
    UINT message_ = 0;

    /**
     * @brief Synchronizes the job and shutdown state.
     */
    std::mutex mutex_;

    /**
     * @brief Wakes the wait thread when it has a job or must stop.
     */
    std::condition_variable wake_;

    /**
     * @brief Retained output awaiting the native vertical blank operation.
     */
    IDXGIOutput* pending_ = nullptr;

    /**
     * @brief Request token to return when the current wait completes.
     */
    WPARAM token_ = 0;

    /**
     * @brief True once the owner requests shutdown.
     */
    bool stopping_ = false;

    /**
     * @brief Dedicated native compositor wait thread, joined during teardown.
     */
    std::thread thread_;
};

}

#endif
