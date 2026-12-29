/**
 * @file vertical-blank.h
 * @brief Waits for DXGI vertical blank without blocking the Win32 message thread.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_VERTICAL_BLANK_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_VERTICAL_BLANK_H

#include <windows.h>
#include <dxgi.h>

#include <chrono>
#include <condition_variable>
#include <optional>
#include <mutex>
#include <thread>

namespace XOS::UI::Detail {

/**
 * @brief Private HWND message carrying the generation and result of a DXGI wait.
 */
inline constexpr UINT kVerticalBlankResult = WM_APP + 0x4e;

/**
 * @brief Owns a lazy native display wait thread for a Win32 window.
 */
class VerticalBlank final {
public:

    /**
     * @brief Store the window used for UI-thread frame delivery.
     * @param window Live HWND that outlives this wait thread.
     */
    explicit VerticalBlank(HWND window);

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

    /**
     * @brief Consume a successful wait once, from either a synchronous resize or the posted
     * message.
     * @param token Token.
     * @return The matching value, or no value if unavailable.
     */
    [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> TakeDeliveryTime(
        WPARAM token);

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
     * @brief Last delivered monitor generation and worker-side monotonic sample.
     */
    WPARAM delivered_token_ = 0;

    /**
     * @brief Timestamp of the most recently delivered refresh event.
     */
    std::optional<std::chrono::steady_clock::time_point> delivered_at_;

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
